//! RFC 0004 §4, punto 2: el prototipo del allocator de la isla, guiado por TCMalloc y el kernel moderno.
//! Sólo mide: no reemplaza a Scudo en el build por defecto (feature `alloc`).
//!
//! Hacia afuera, el contrato de C: `malloc`, `free`, `calloc`, `realloc`, `aligned_alloc`,
//! `posix_memalign`, `memalign`, `valloc`, `pvalloc` y `malloc_usable_size` (los que Scudo exporta y
//! entregan memoria), más los 20 `operator new`/`delete` de libc++ y una entrada para el `GlobalAlloc`
//! de Rust. Adentro, tres zonas:
//! - **C** (la familia de malloc: Mesa, el runtime de Swift, libdispatch),
//! - **C++** (`operator new`: libc++, ACO de Mesa),
//! - **Rust** (`midland_rust_alloc`/`midland_rust_free`).
//!
//! Cada `free` se verifica contra la tabla del allocator, que vive aparte de los bloques
//! ([`arena`]): un puntero que no es de la arena, de otra zona, que no cae en el borde de un bloque, o
//! cuyo bit `vivo` ya está apagado (un free doble) aborta con mensaje (regla 5). Lo que no se detecta:
//! un acceso de C a un bloque ya liberado sin pasar por el allocator (RFC 0004 §1, el límite).
mod arena;
mod cache;
mod clases;
mod transferencia;

use arena::{CHICO, GRANDE, LIBRE, SPAN};
use clases::{CLASES, MAX_CHICO, NCLASES};
use core::ffi::c_void;
use transferencia::LOTE;
use core::sync::atomic::{AtomicU8, Ordering};

const ZONA_C: usize = 0;
const ZONA_CXX: usize = 1;
const ZONA_RUST: usize = 2;
const NOMBRES: [&str; 3] = ["C (malloc)", "C++ (operator new)", "Rust"];
const ENOMEM: i32 = 12;
const EINVAL: i32 = 22;

static INICIO: AtomicU8 = AtomicU8::new(0);

// Doc 31, sólo para medir (features `medir-*`): cada verificación se puede apagar por separado.
const VIVO: bool = !cfg!(feature = "medir-sin-vivo");
const ZONA: bool = !cfg!(feature = "medir-sin-zona");
const BORDE: bool = !cfg!(feature = "medir-sin-borde");
/// Sólo para medir cuánto cuesta el `lock` de las dos RMW del bitmap: con esta feature son una carga y un
/// store comunes, que pierden actualizaciones si dos hilos tocan bloques de la misma palabra (incorrecto con
/// hilos; la batería de 8 hilos no vale con ella).
const VIVO_SIN_LOCK: bool = cfg!(feature = "medir-vivo-sin-lock");

/// Prende (`prender`) o apaga el bit `b` de una palabra de `vivo`; devuelve la palabra de antes.
#[inline(always)]
fn tocar_vivo(w: &core::sync::atomic::AtomicU64, b: usize, prender: bool) -> u64 {
    if VIVO_SIN_LOCK {
        let antes = w.load(Ordering::Relaxed);
        w.store(if prender { antes | 1 << b } else { antes & !(1 << b) }, Ordering::Relaxed);
        antes
    } else if prender {
        w.fetch_or(1 << b, Ordering::Relaxed)
    } else {
        w.fetch_and(!(1 << b), Ordering::Relaxed)
    }
}

fn muere(qué: &str, p: usize) -> ! {
    let mut buf = [0u8; 160];
    let mut n = 0;
    for b in "midland-alloc: ".bytes().chain(qué.bytes()).chain(" (0x".bytes()) {
        buf[n] = b;
        n += 1;
    }
    for k in (0..16).rev() {
        buf[n] = b"0123456789abcdef"[(p >> (k * 4)) & 15];
        n += 1;
    }
    for b in ")\n".bytes() {
        buf[n] = b;
        n += 1;
    }
    crate::sys::die(unsafe { core::str::from_utf8_unchecked(&buf[..n]) })
}

#[inline]
fn listo() {
    if INICIO.load(Ordering::Acquire) == 2 {
        return;
    }
    iniciar_lento();
}

#[cold]
fn iniciar_lento() {
    if INICIO.compare_exchange(0, 1, Ordering::AcqRel, Ordering::Acquire).is_ok() {
        if !arena::iniciar() || !cache::iniciar() {
            crate::sys::die("midland-alloc: el kernel no dio la memoria de la arena\n");
        }
        INICIO.store(2, Ordering::Release);
        return;
    }
    while INICIO.load(Ordering::Acquire) != 2 {
        core::hint::spin_loop();
    }
}

// ── El camino rápido (doc 31) ──
//
// Medido antes de cambiarlo (docs/medidas/30-alloc-rapido-perfil.txt): 228 instrucciones y 43 ciclos por
// par malloc+free de 64 B, contra 74 y 16 de TCMalloc. Lo que no era verificación: malloc → reservar →
// pop y free → liberar → push eran cuatro llamadas, reservar guardaba 6 registros y 280 bytes de pila
// (los lotes del camino lento), la clase salía de una cadena de comparaciones, y cada operación
// preguntaba si el allocator y rseq estaban listos. Ahora el camino rápido es inline y sin pila: pop o
// push en rseq, la tabla y el bitmap; todo lo demás (arrancar, registrar rseq, la central, lo grande, lo
// alineado, los errores) va en funciones frías aparte.

/// Marca vivo el bloque `p` (de la clase `cl`) que entregó la caché o la central. Si ya lo estaba, se
/// entregó dos veces: el allocator está roto.
#[inline(always)]
fn marcar_vivo(p: usize, cl: usize) {
    if !VIVO {
        return;
    }
    let s = (p - arena::base()) >> arena::SPAN_SHIFT;
    let b = clases::indice(p & (SPAN - 1), cl);
    if if arena::VIVO_BYTES { tocar_vivo_b(s, b, 1) } else { tocar_vivo(&arena::vivo(s)[(b >> 6) & 63], b & 63, true) & (1 << (b & 63)) != 0 } {
        muere("un bloque libre ya estaba vivo: el allocator está roto", p);
    }
}

/// `vivo` en bytes (feature `vivo-bytes`): escribe `nuevo` y devuelve si el byte estaba prendido. Una carga
/// y un store comunes, sin `lock` (ver arena::VIVO_BYTES).
#[inline(always)]
fn tocar_vivo_b(s: usize, b: usize, nuevo: u8) -> bool {
    let v = &arena::vivo_b(s)[b & 4095];
    let antes = v.load(Ordering::Relaxed);
    v.store(nuevo, Ordering::Relaxed);
    antes != 0
}

/// Una reserva con la alineación de siempre (16).
#[inline(always)]
fn reservar(zona: usize, n: usize) -> *mut u8 {
    let Some(cl) = clases::clase(n) else { return reservar_general(zona, n, 16) };
    let p = cache::pop(zona, cl);
    if p == 0 {
        return reservar_lento(zona, cl);
    }
    marcar_vivo(p, cl);
    p as *mut u8
}

/// La caché no dio nada: puede que el allocator no haya arrancado, que el hilo no tenga rseq todavía, o
/// que la pila esté vacía. Un lote de la caché de transferencia o, si no hay, de la central; uno sale, el
/// resto a la caché (si entra).
#[cold]
#[inline(never)]
fn reservar_lento(zona: usize, cl: usize) -> *mut u8 {
    listo();
    if cache::registrar() {
        let p = cache::pop(zona, cl);
        if p != 0 {
            marcar_vivo(p, cl);
            return p as *mut u8;
        }
    }
    let mut lote = [0usize; LOTE];
    let mut k = transferencia::sacar(zona, cl, &mut lote);
    if k == 0 {
        k = arena::sacar(zona, cl, &mut lote);
        if k == 0 {
            return core::ptr::null_mut();
        }
    }
    // El último sale (el más caliente, si vino de la transferencia); los demás, a la caché.
    let p = lote[k - 1];
    let mut ns = 0;
    for j in 0..k - 1 {
        if !cache::push(zona, cl, lote[j]) {
            lote[ns] = lote[j];
            ns += 1;
        }
    }
    if ns > 0 {
        devolver_lote(zona, cl, &lote[..ns]);
    }
    cache::nota_indice();
    marcar_vivo(p, cl);
    arena::quizas_mantener();
    p as *mut u8
}

/// Bloques que no entran en la caché: a la de transferencia, y lo que no entre ahí, a su span.
fn devolver_lote(zona: usize, cl: usize, ps: &[usize]) {
    let k = transferencia::meter(zona, cl, ps);
    if k < ps.len() {
        arena::meter(zona, cl, &ps[k..]);
    }
    arena::quizas_mantener();
}

/// Toda reserva que no es chica con alineación 16: lo grande (una corrida de spans, alineada a 64 KiB; más
/// alineación que eso no se da) y lo alineado (`al` es la alineación pedida).
#[cold]
#[inline(never)]
fn reservar_general(zona: usize, n: usize, al: usize) -> *mut u8 {
    listo();
    let cl = if al <= 16 { clases::clase(n) } else { clases::clase_alineada(n, al) };
    let Some(cl) = cl else {
        if al > SPAN {
            return core::ptr::null_mut();
        }
        arena::quizas_mantener();
        return arena::grande(zona, n) as *mut u8;
    };
    if cache::registrar() {
        let p = cache::pop(zona, cl);
        if p != 0 {
            marcar_vivo(p, cl);
            return p as *mut u8;
        }
    }
    reservar_lento(zona, cl)
}

/// El free de un bloque chico: el puntero tiene que estar en la arena, en un span chico de esta zona, en
/// el borde de un bloque y vivo. Si no, o si es grande, al camino lento (que muere con el motivo).
#[inline(always)]
fn liberar(zona: usize, p: *mut u8) {
    let p = p as usize;
    // Antes de arrancar, la base vale 1 << 63: ningún puntero de usuario (ni NULL) cae en la arena.
    let off = p.wrapping_sub(arena::base());
    if off >= arena::ARENA {
        return liberar_lento(zona, p);
    }
    let s = off >> arena::SPAN_SHIFT;
    // Una sola carga: estado y zona en los dos bytes de abajo, la clase en el tercero.
    let h = arena::cab(s).load(Ordering::Acquire);
    let (mascara, esperado) = if ZONA { (0xffff, arena::cabecera(CHICO, zona, 0)) } else { (0xff, CHICO) };
    if h & mascara != esperado {
        return liberar_lento(zona, p);
    }
    let cl = (h >> 16) as usize;
    if cl >= NCLASES {
        muere("la tabla del allocator tiene una clase que no existe", p);
    }
    if BORDE || VIVO {
        let bo = off & (SPAN - 1);
        let b = clases::indice(bo, cl);
        if BORDE && b * CLASES[cl] as usize != bo {
            muere("free de un puntero que no es el comienzo de un bloque", p);
        }
        if VIVO {
            let estaba = if arena::VIVO_BYTES {
                tocar_vivo_b(s, b, 0)
            } else {
                tocar_vivo(&arena::vivo(s)[(b >> 6) & 63], b & 63, false) & (1 << (b & 63)) != 0
            };
            if !estaba {
                muere("free doble", p);
            }
        }
    }
    if !cache::push(zona, cl, p) {
        desbordar(zona, cl, p);
    }
}

/// La caché no recibió el bloque (llena, parada, o el hilo sin rseq todavía). Si está llena, la mitad
/// (un lote, con `p`) pasa de una vez a la caché de transferencia, como en TCMalloc.
#[cold]
#[inline(never)]
fn desbordar(zona: usize, cl: usize, p: usize) {
    if cache::registrar() && cache::push(zona, cl, p) {
        return;
    }
    let mut lote = [0usize; LOTE];
    lote[0] = p;
    let mut k = 1;
    while k < LOTE {
        let q = cache::pop(zona, cl);
        if q == 0 {
            break;
        }
        lote[k] = q;
        k += 1;
    }
    devolver_lote(zona, cl, &lote[..k]);
}

/// Todo free que no es el de un bloque chico de su zona: NULL, antes de arrancar, punteros ajenos,
/// bloques grandes, y los errores.
#[cold]
#[inline(never)]
fn liberar_lento(zona: usize, p: usize) {
    if p == 0 {
        return;
    }
    listo();
    let Some(s) = arena::span_de(p) else { muere("free de un puntero que no es de este allocator", p) };
    let h = arena::cab(s).load(Ordering::Acquire);
    let z = (h >> 8 & 0xff) as usize;
    match h & 0xff {
        CHICO => {
            if ZONA && z != zona {
                cruzado(zona, z, p);
            }
            // Arrancó entre la lectura de la base y ésta: el camino de siempre.
            liberar(zona, p as *mut u8)
        }
        GRANDE => {
            if ZONA && z != zona {
                cruzado(zona, z, p);
            }
            if p != arena::dir_span(s) {
                muere("free de un puntero que no es el comienzo de un bloque grande", p);
            }
            if arena::cab(s).compare_exchange(h, LIBRE, Ordering::AcqRel, Ordering::Relaxed).is_err() {
                muere("free doble (grande)", p);
            }
            // Sin MADV_FREE: queda para `mantener`, si nadie la vuelve a usar (doc 31).
            arena::devolver(s, arena::resto(s).n.load(Ordering::Relaxed) as usize, false);
            arena::quizas_mantener();
        }
        _ => muere("free doble, o de un puntero que no es de un bloque", p),
    }
}

#[cold]
fn cruzado(quien: usize, dueño: usize, p: usize) -> ! {
    let mut msg = [0u8; 120];
    let mut n = 0;
    for b in "free cruzado entre zonas: libera ".bytes().chain(NOMBRES[quien].bytes()).chain(", es de ".bytes()).chain(NOMBRES[dueño].bytes()) {
        if n < msg.len() {
            msg[n] = b;
            n += 1;
        }
    }
    muere(unsafe { core::str::from_utf8_unchecked(&msg[..n]) }, p)
}

fn tamaño(p: usize) -> usize {
    let Some(s) = arena::span_de(p) else { muere("malloc_usable_size de un puntero ajeno", p) };
    let h = arena::cab(s).load(Ordering::Acquire);
    match h & 0xff {
        CHICO => CLASES[(h >> 16) as usize] as usize,
        GRANDE => arena::resto(s).n.load(Ordering::Relaxed) as usize * SPAN,
        _ => muere("malloc_usable_size de un bloque libre", p),
    }
}

fn set_errno(e: i32) {
    unsafe extern "C" {
        fn __llvm_libc_errno() -> *mut i32;
    }
    unsafe { *__llvm_libc_errno() = e };
}

// ── La familia de malloc (zona C) ──

#[unsafe(no_mangle)]
pub extern "C" fn malloc(n: usize) -> *mut c_void {
    let p = reservar(ZONA_C, n);
    if p.is_null() {
        set_errno(ENOMEM);
    }
    p.cast()
}
#[unsafe(no_mangle)]
pub extern "C" fn free(p: *mut c_void) {
    liberar(ZONA_C, p.cast());
}
#[unsafe(no_mangle)]
pub extern "C" fn calloc(n: usize, s: usize) -> *mut c_void {
    let Some(t) = n.checked_mul(s) else {
        set_errno(ENOMEM);
        return core::ptr::null_mut();
    };
    let p = reservar(ZONA_C, t);
    if p.is_null() {
        set_errno(ENOMEM);
    } else {
        unsafe { core::ptr::write_bytes(p, 0, t) };
    }
    p.cast()
}
#[unsafe(no_mangle)]
pub extern "C" fn realloc(p: *mut c_void, n: usize) -> *mut c_void {
    if p.is_null() {
        return malloc(n);
    }
    let viejo = tamaño(p as usize);
    // Si entra en el mismo bloque y no desperdicia más de la mitad, queda donde está.
    if n <= viejo && (viejo <= MAX_CHICO && n > viejo / 2 || viejo > MAX_CHICO && n > MAX_CHICO) {
        return p;
    }
    let q = malloc(n);
    if q.is_null() {
        return q;
    }
    unsafe { core::ptr::copy_nonoverlapping(p as *const u8, q as *mut u8, viejo.min(n)) };
    free(p);
    q
}
#[unsafe(no_mangle)]
pub extern "C" fn aligned_alloc(al: usize, n: usize) -> *mut c_void {
    // C17 (DR 460): el tamaño no tiene que ser múltiplo de la alineación.
    if !al.is_power_of_two() {
        set_errno(EINVAL);
        return core::ptr::null_mut();
    }
    let p = reservar_general(ZONA_C, n, al.max(16));
    if p.is_null() {
        set_errno(ENOMEM);
    }
    p.cast()
}
#[unsafe(no_mangle)]
pub extern "C" fn memalign(al: usize, n: usize) -> *mut c_void {
    aligned_alloc(al, n)
}
#[unsafe(no_mangle)]
pub extern "C" fn posix_memalign(pp: *mut *mut c_void, al: usize, n: usize) -> i32 {
    if !al.is_power_of_two() || al < core::mem::size_of::<usize>() {
        return EINVAL;
    }
    let p = reservar_general(ZONA_C, n, al.max(16));
    if p.is_null() {
        return ENOMEM;
    }
    unsafe { *pp = p.cast() };
    0
}
#[unsafe(no_mangle)]
pub extern "C" fn valloc(n: usize) -> *mut c_void {
    aligned_alloc(4096, n)
}
#[unsafe(no_mangle)]
pub extern "C" fn pvalloc(n: usize) -> *mut c_void {
    aligned_alloc(4096, n.div_ceil(4096).max(1) * 4096)
}
#[unsafe(no_mangle)]
pub extern "C" fn malloc_usable_size(p: *mut c_void) -> usize {
    if p.is_null() { 0 } else { tamaño(p as usize) }
}

// ── operator new / delete (zona C++): los 20 de libc++ (stdlib_new_delete.cpp.o) ──
// Sin excepciones: si no hay memoria, el new que lanza aborta con mensaje; el nothrow devuelve NULL.

#[inline(always)]
fn nuevo(n: usize, al: usize, lanza: bool) -> *mut c_void {
    let p = if al <= 16 { reservar(ZONA_CXX, n.max(1)) } else { reservar_general(ZONA_CXX, n.max(1), al) };
    if p.is_null() && lanza {
        crate::sys::die("midland-alloc: operator new sin memoria\n");
    }
    p.cast()
}
macro_rules! new_delete {
    ($($nombre:ident ( $($a:ident : $t:ty),* ) -> $r:ty => $cuerpo:expr;)*) => {
        $( #[unsafe(no_mangle)] pub extern "C" fn $nombre($($a: $t),*) -> $r { $cuerpo } )*
    };
}
new_delete! {
    _Znwm(n: usize) -> *mut c_void => nuevo(n, 16, true);
    _Znam(n: usize) -> *mut c_void => nuevo(n, 16, true);
    _ZnwmRKSt9nothrow_t(n: usize, _t: *const c_void) -> *mut c_void => nuevo(n, 16, false);
    _ZnamRKSt9nothrow_t(n: usize, _t: *const c_void) -> *mut c_void => nuevo(n, 16, false);
    _ZnwmSt11align_val_t(n: usize, a: usize) -> *mut c_void => nuevo(n, a, true);
    _ZnamSt11align_val_t(n: usize, a: usize) -> *mut c_void => nuevo(n, a, true);
    _ZnwmSt11align_val_tRKSt9nothrow_t(n: usize, a: usize, _t: *const c_void) -> *mut c_void => nuevo(n, a, false);
    _ZnamSt11align_val_tRKSt9nothrow_t(n: usize, a: usize, _t: *const c_void) -> *mut c_void => nuevo(n, a, false);
    _ZdlPv(p: *mut c_void) -> () => liberar(ZONA_CXX, p.cast());
    _ZdaPv(p: *mut c_void) -> () => liberar(ZONA_CXX, p.cast());
    _ZdlPvm(p: *mut c_void, _n: usize) -> () => liberar(ZONA_CXX, p.cast());
    _ZdaPvm(p: *mut c_void, _n: usize) -> () => liberar(ZONA_CXX, p.cast());
    _ZdlPvRKSt9nothrow_t(p: *mut c_void, _t: *const c_void) -> () => liberar(ZONA_CXX, p.cast());
    _ZdaPvRKSt9nothrow_t(p: *mut c_void, _t: *const c_void) -> () => liberar(ZONA_CXX, p.cast());
    _ZdlPvSt11align_val_t(p: *mut c_void, _a: usize) -> () => liberar(ZONA_CXX, p.cast());
    _ZdaPvSt11align_val_t(p: *mut c_void, _a: usize) -> () => liberar(ZONA_CXX, p.cast());
    _ZdlPvmSt11align_val_t(p: *mut c_void, _n: usize, _a: usize) -> () => liberar(ZONA_CXX, p.cast());
    _ZdaPvmSt11align_val_t(p: *mut c_void, _n: usize, _a: usize) -> () => liberar(ZONA_CXX, p.cast());
    _ZdlPvSt11align_val_tRKSt9nothrow_t(p: *mut c_void, _a: usize, _t: *const c_void) -> () => liberar(ZONA_CXX, p.cast());
    _ZdaPvSt11align_val_tRKSt9nothrow_t(p: *mut c_void, _a: usize, _t: *const c_void) -> () => liberar(ZONA_CXX, p.cast());
}

// ── Rust (zona Rust): lo que llamaría el GlobalAlloc de midland-rt, sin el ABI de malloc ──

#[unsafe(no_mangle)]
pub extern "C" fn midland_rust_alloc(n: usize, al: usize) -> *mut u8 {
    if al <= 16 { reservar(ZONA_RUST, n) } else { reservar_general(ZONA_RUST, n, al) }
}
#[unsafe(no_mangle)]
pub extern "C" fn midland_rust_free(p: *mut u8) {
    liberar(ZONA_RUST, p);
}

// ── Diagnóstico (para las pruebas: rust/tests/alloc_midland) ──

/// Lo que devolvió el kernel en el arranque y el estado de las cachés, en `out` (14 valores):
/// [MADV_HUGEPAGE, MADV_GUARD_INSTALL de la tabla, mseal de la tabla, membarrier REGISTER, hilos sin
/// rseq, el índice más alto visto, bloques en cachés (las de los índices y la de transferencia), índices
/// con algo en caché, bytes de la tabla, dirección de la tabla, 1 si el índice es cpu_id (0: mm_cid), bytes
/// de las cachés, MADV_DONTDUMP de la arena, dirección de la arena].
#[unsafe(no_mangle)]
pub extern "C" fn midland_alloc_info(out: *mut i64) {
    listo();
    let (b, i) = cache::en_caches();
    let b = b + transferencia::en_pilas();
    let v: [i64; 14] = [
        arena::R_HUGEPAGE.load(Ordering::Relaxed),
        arena::R_GUARDA.load(Ordering::Relaxed),
        arena::R_MSEAL.load(Ordering::Relaxed),
        cache::R_MEMBARRIER.load(Ordering::Relaxed) as i64,
        cache::SIN_RSEQ.load(Ordering::Relaxed) as i64,
        cache::IDX_VISTO_MAX.load(Ordering::Relaxed) as i64,
        b as i64,
        i as i64,
        arena::META_BYTES.load(Ordering::Relaxed) as i64,
        arena::meta_base() as i64,
        (cache::INDICE == "cpu_id") as i64,
        cache::BYTES as i64,
        arena::R_DONTDUMP.load(Ordering::Relaxed),
        arena::base() as i64,
    ];
    for (k, x) in v.iter().enumerate() {
        unsafe { *out.add(k) = *x };
    }
}
/// Vacía las cachés de todos los hilos (membarrier) y la de transferencia; -1 si no se pudo. Devuelve los
/// bloques movidos.
#[unsafe(no_mangle)]
pub extern "C" fn midland_alloc_vaciar() -> i64 {
    listo();
    // Las cachés de los índices primero (sus bloques pueden caer en la de transferencia), después ésa.
    cache::vaciar().map_or(-1, |n| (n + transferencia::vaciar()) as i64)
}
/// Devuelve al kernel los spans chicos sin bloques afuera (MADV_FREE). Devuelve cuántos.
#[unsafe(no_mangle)]
pub extern "C" fn midland_alloc_recortar() -> i64 {
    listo();
    arena::recortar() as i64
}
/// Una pasada de mantenimiento: devuelve al kernel (MADV_FREE) lo que lleva `arena::EDAD` pasadas sin
/// usarse. Corre sola desde los caminos lentos; esto es para quien sabe que el proceso queda quieto (un
/// bucle de eventos sin trabajo). Devuelve cuántos spans devolvió.
#[unsafe(no_mangle)]
pub extern "C" fn midland_alloc_mantener() -> i64 {
    listo();
    arena::mantener(arena::EDAD) as i64
}
/// Cuántas pasadas de mantenimiento hubo (automáticas y pedidas).
#[unsafe(no_mangle)]
pub extern "C" fn midland_alloc_pasadas() -> i64 {
    arena::PASADA.load(Ordering::Relaxed) as i64
}
/// El índice de caché de este hilo (mm_cid o cpu_id), o -1 sin rseq.
#[unsafe(no_mangle)]
pub extern "C" fn midland_alloc_indice() -> i64 {
    listo();
    let i = cache::indice();
    if i == u32::MAX { -1 } else { i as i64 }
}
const _: () = assert!(NCLASES == 28);
