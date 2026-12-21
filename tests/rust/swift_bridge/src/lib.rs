//! #24: el lado Rust del puente Swift–Rust. Exporta por el ABI de C un `EventFd` de
//! `midland-kernel` cuyo dueño, del otro lado, es un tipo `~Copyable` de Swift
//! (`swift/EventFD.swift`). El contrato:
//!
//! - `midland_eventfd_new` entrega el fd: desde ahí el dueño es quien lo recibió (Swift), y
//!   Rust no guarda nada.
//! - `midland_eventfd_signal` / `midland_eventfd_take` lo toman prestado: no lo cierran.
//! - `midland_fd_close` lo consume: lo vuelve a envolver en un `OwnedFd` y lo cierra una vez. Si
//!   alguien lo cerró antes, el `close` da `EBADF` y `OwnedFd` falla ruidoso (panic → abort con
//!   mensaje, ADR 0003 §1): un doble cierre no pasa en silencio.
//! - `midland_fd_is_open` es sólo para la prueba (`fcntl(F_GETFD)`).
#![no_std]

extern crate midland_rt;

use midland_kernel::event_fd::EventFd;
use midland_kernel::OwnedFd;
use midland_uapi::consts::F_GETFD;
use midland_uapi::raw;

/// Un eventfd nuevo. Devuelve el fd (el que llama pasa a ser su dueño) o `-errno`.
#[unsafe(no_mangle)]
pub extern "C" fn midland_eventfd_new() -> i32 {
    match EventFd::new() {
        Ok(e) => e.into_fd().into_raw(),
        Err(e) => -(e.0 as i32),
    }
}

/// Suma `n` al contador (presta el fd). 0 o `-errno`.
#[unsafe(no_mangle)]
pub extern "C" fn midland_eventfd_signal(fd: i32, n: u64) -> i32 {
    // SAFETY: el que llama es dueño de `fd` y lo mantiene abierto durante la llamada; se
    // envuelve para usar el tipo y se suelta sin cerrar (into_fd + into_raw).
    let e = EventFd::from_fd(unsafe { OwnedFd::from_raw(fd) });
    let r = e.signal(n);
    e.into_fd().into_raw();
    match r {
        Ok(()) => 0,
        Err(e) => -(e.0 as i32),
    }
}

/// Lee y pone en 0 el contador (presta el fd). El valor, 0 si no había señal, o `-errno`.
#[unsafe(no_mangle)]
pub extern "C" fn midland_eventfd_take(fd: i32) -> i64 {
    // SAFETY: como en midland_eventfd_signal.
    let e = EventFd::from_fd(unsafe { OwnedFd::from_raw(fd) });
    let r = e.take();
    e.into_fd().into_raw();
    match r {
        Ok(v) => v.unwrap_or(0) as i64,
        Err(e) => -(e.0 as i64),
    }
}

/// Consume el fd: lo cierra exactamente una vez. 0 o `-errno` (EINTR/EIO: el fd quedó cerrado
/// igual). Un `EBADF` es un doble cierre: falla ruidoso.
#[unsafe(no_mangle)]
pub extern "C" fn midland_fd_close(fd: i32) -> i32 {
    // SAFETY: el que llama entrega la propiedad de `fd`.
    let owned = unsafe { OwnedFd::from_raw(fd) };
    match owned.close() {
        Ok(()) => 0,
        Err(e) if e == midland_uapi::fd::Errno::EBADF => {
            panic!("midland_fd_close({fd}): EBADF, el fd ya estaba cerrado: doble cierre")
        }
        Err(e) => -(e.0 as i32),
    }
}

/// Sólo para las pruebas: si `fd` está abierto en este proceso.
#[unsafe(no_mangle)]
pub extern "C" fn midland_fd_is_open(fd: i32) -> bool {
    (unsafe { raw::fcntl(fd as u32, F_GETFD, 0) }) >= 0
}

/// Sólo para las pruebas: cuántos fds tiene abiertos el proceso, contando `/proc/self/fd` (sin
/// `.` y `..`, y sin el fd del propio listado, que se abre y se cierra adentro).
#[unsafe(no_mangle)]
pub extern "C" fn midland_open_fd_count() -> i32 {
    let mut n = 0i32;
    let r = midland_kernel::dir::for_each(c"/proc/self/fd", |name| {
        if name != b"." && name != b".." {
            n += 1;
        }
        true
    });
    match r {
        Ok(()) => n - 1, // el fd del directorio que for_each tiene abierto mientras lista
        Err(e) => -(e.0 as i32),
    }
}

/// Sólo para las pruebas: escribe `len` bytes en el fd 1 con write(2), sin stdio. La prueba no
/// usa `print` de Swift: `print` toma el lock de stdout con flockfile, y con la libc de hoy eso se
/// cuelga (#35, sin decidir). 0 o `-errno`.
#[unsafe(no_mangle)]
pub extern "C" fn midland_test_write(buf: *const u8, len: usize) -> i32 {
    let mut off = 0usize;
    while off < len {
        // SAFETY: el que llama garantiza `len` bytes válidos en `buf`.
        let r = unsafe { raw::write(1, buf.add(off), (len - off) as u64) };
        if r == -(midland_uapi::consts::EINTR as isize) {
            continue;
        }
        if r < 0 {
            return r as i32;
        }
        off += r as usize;
    }
    0
}

/// Sólo para las pruebas: termina el proceso con `code` (exit de la libc: corre atexit y vacía
/// stdio). Así el resultado llega por el código de salida, sin fatalError.
#[unsafe(no_mangle)]
pub extern "C" fn midland_test_exit(code: i32) -> ! {
    unsafe extern "C" {
        fn exit(code: i32) -> !;
    }
    unsafe { exit(code) }
}

/// Sólo para el control negativo: que el abort siga siendo ruidoso (mensaje y exit 134) pero no
/// deje un core dump. Con core_pattern a un pipe (systemd-coredump en Fedora), el kernel ignora
/// RLIMIT_CORE salvo el valor especial 1 (fs/coredump.c:982-1000): medido, con `ulimit -c 0` se
/// sigue invocando systemd-coredump y suma una entrada (sin guardar el core). Marcar el proceso no
/// "dumpable" hace que el kernel no genere nada (fs/coredump.c:1087). 0 o `-errno`.
#[unsafe(no_mangle)]
pub extern "C" fn midland_test_no_coredump() -> i32 {
    unsafe extern "C" {
        fn prctl(option: i32, ...) -> i32;
    }
    const PR_SET_DUMPABLE: i32 = 4; // include/uapi/linux/prctl.h
    if unsafe { prctl(PR_SET_DUMPABLE, 0 as core::ffi::c_ulong) } == 0 { 0 } else { -1 }
}
