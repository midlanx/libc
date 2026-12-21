//! #35: la salida estándar de Swift sin el stdio de C (anexo C.15 del RFC 0001, opción 2; William,
//! 2026-12-01: "ok hagamos esto. de una vez").
//!
//! Sólo la usa el runtime de Swift compilado con `patches/swift/0004-print-salida-rust.patch` (de core/swift), que
//! cambia sus tres stubs de salida (`_swift_stdlib_flockfile_stdout`, `_swift_stdlib_fwrite_stdout` y
//! `_swift_stdlib_funlockfile_stdout`) por estas tres funciones. Por qué: con el `FILE` de `stdout` de
//! LLVM libc, `print` se cuelga (el lock de `FILE`, anexo B, B.1). Nada más del runtime ni de la libc
//! cambia.
//!
//! Las syscalls son las de `sys::sc`, como en el resto de `libc-rt` (`write` = 1, `poll` = 7): la isla
//! habla con el kernel con sus propias syscalls crudas y no depende de `midland-uapi` (que sólo
//! entra, opcional, con la feature `alloc`). Sumarlo acá obligaría a hacerlo dependencia de todo
//! el build de la isla por dos números de la ABI de x86_64 que no cambian.
//!
//! El diseño:
//! - un búfer por hilo (`#[thread_local]`, 4096 B = `PIPE_BUF`), sin locks: cada hilo junta lo
//!   suyo y nadie más lo toca;
//! - `print` de Swift hace `_lock()`, una o más `write` (los ítems, los separadores y el
//!   terminador) y `_unlock()`. Acá `lock` sólo cuenta la profundidad; `write` copia al búfer; y el
//!   `unlock` que deja la profundidad en 0 vacía el búfer con **una sola syscall `write(1, …)`**. Una
//!   línea de `print` es entonces un `write`;
//! - **cuándo se mezclan las líneas de varios hilos:** nunca dentro de una línea de hasta
//!   `PIPE_BUF` (4096 B) en una pipe, porque el kernel hace atómico un `write` de hasta ese tamaño
//!   (pipe(7)). En un archivo regular, cada `write` avanza el offset con el lock `f_pos` del kernel
//!   (`FMODE_ATOMIC_POS`, desde 3.14), así que tampoco se pisan. Una línea más larga que el búfer
//!   sale en varios `write` y otra línea puede caer entre ellos, como en una pipe con cualquier
//!   libc;
//! - **al salir:** no queda nada por vaciar, porque cada `print` termina con su `write`. Lo único
//!   que se pierde es un `print` que otro hilo está armando justo cuando el proceso llama a `exit`
//!   (su búfer no llegó al `unlock`): no se cuelga, porque no hay lock que esperar. Tampoco sale lo
//!   que un `print` ya había juntado si él mismo muere en medio (un `description` que hace
//!   `fatalError` mientras se arma la línea): como con cualquier stdio, una línea a medias no sale.
//!   Un `fatalError` después de un `print` no pierde nada: la línea ya salió con su `write`;
//! - el orden con el stdio de C: lo que C deja en el búfer del `FILE` de `stdout` (`printf` sin
//!   `fflush`) sale cuando C lo vacía; lo de Swift sale ya. Si un mismo programa mezcla `printf` de C
//!   y `print` de Swift hacia una pipe o un archivo, el orden entre los dos puede cambiar.

use crate::sys;

const BUF: usize = 4096;
const EINTR: isize = -4;
const EAGAIN: isize = -11;
const SYS_POLL: usize = 7;
const POLLOUT: i16 = 0x4;

#[repr(C)]
struct PollFd {
    fd: i32,
    events: i16,
    revents: i16,
}

/// Avisa una sola vez (stderr, sin stdio) que la salida se descartó: `print` no tiene por dónde
/// devolver el error, pero tampoco se pierde en silencio (regla 5).
static AVISADO: core::sync::atomic::AtomicBool = core::sync::atomic::AtomicBool::new(false);

struct Salida {
    depth: u32,
    len: usize,
    buf: [u8; BUF],
}

#[thread_local]
static mut SALIDA: Salida = Salida { depth: 0, len: 0, buf: [0; BUF] };

/// `write(1, …)` completo: reintenta con `EINTR`, sigue con lo que falte si el kernel escribió menos
/// y, si la salida es no bloqueante y está llena (`EAGAIN`), espera con `poll(POLLOUT)`: un `print` no
/// descarta nada porque el lector vaya lento. Con otro error (`EBADF`, `ENOSPC`, `EIO`…) deja de
/// intentar, como `fwrite`, que devuelve menos y `print` lo ignora, pero avisa una vez por stderr;
/// `EPIPE` llega con su SIGPIPE.
fn write_all(mut p: *const u8, mut n: usize) {
    while n > 0 {
        // SAFETY: `p` apunta a `n` bytes legibles (el búfer del hilo o lo que pasó Swift).
        let r = unsafe { sys::sc(sys::SYS_WRITE, 1, p as usize, n, 0, 0, 0) };
        if r == EINTR {
            continue;
        }
        if r == EAGAIN {
            let mut pfd = PollFd { fd: 1, events: POLLOUT, revents: 0 };
            // SAFETY: `pfd` es un `struct pollfd` válido y vive durante la syscall.
            unsafe { sys::sc(SYS_POLL, &mut pfd as *mut PollFd as usize, 1, usize::MAX, 0, 0, 0) };
            continue;
        }
        if r <= 0 {
            if r < 0 && !AVISADO.swap(true, core::sync::atomic::Ordering::Relaxed) {
                sys::warn("midland: print: write(1) falló, la salida se descarta (#35)\n");
            }
            return;
        }
        let r = r as usize;
        // SAFETY: el kernel escribió `r <= n` bytes.
        p = unsafe { p.add(r) };
        n -= r;
    }
}

fn flush(s: &mut Salida) {
    if s.len > 0 {
        write_all(s.buf.as_ptr(), s.len);
        s.len = 0;
    }
}

fn this() -> &'static mut Salida {
    // SAFETY: es `#[thread_local]`: cada hilo tiene la suya y sólo ese hilo la toca. Ninguna de las
    // tres funciones se llama a sí misma, así que no hay dos `&mut` vivos a la vez.
    unsafe { &mut *core::ptr::addr_of_mut!(SALIDA) }
}

/// `_Stdout._lock()` de Swift: empieza un `print` (o un `dump`). Sin lock: sólo la profundidad.
#[unsafe(no_mangle)]
pub extern "C" fn midland_swift_stdout_lock() {
    let s = this();
    s.depth += 1;
}

/// `_Stdout._unlock()` de Swift: al cerrar el de afuera, el `print` entero sale en un `write`.
#[unsafe(no_mangle)]
pub extern "C" fn midland_swift_stdout_unlock() {
    let s = this();
    if s.depth == 0 {
        sys::die("midland_swift_stdout_unlock: unlock sin lock (#35)\n");
    }
    s.depth -= 1;
    if s.depth == 0 {
        flush(s);
    }
}

/// `_Stdout.write` de Swift: copia al búfer del hilo. Devuelve los bytes aceptados (todos).
/// Fuera de un `lock` (nadie en el stdlib 6.3.3 lo hace, pero el stub es público) sale enseguida.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn midland_swift_stdout_write(p: *const u8, n: usize) -> usize {
    let s = this();
    if n > BUF - s.len {
        flush(s);
        if n >= BUF {
            // Más grande que el búfer: sale directo, en uno o más `write` (ver arriba).
            write_all(p, n);
            return n;
        }
    }
    // SAFETY: `p` tiene `n` bytes (lo garantiza el stub de Swift) y entran en el búfer.
    unsafe { core::ptr::copy_nonoverlapping(p, s.buf.as_mut_ptr().add(s.len), n) };
    s.len += n;
    if s.depth == 0 {
        flush(s);
    }
    n
}
