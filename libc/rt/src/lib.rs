//! El runtime de la isla de la libc, en Rust y sin libc: los hilos (`pthread_create`, `thrd_create`, join, detach, exit),
//! `malloc` y compañía, los datos por thread (`pthread_key_*`, `tss_*`), los destructores `thread_local` de C++, el fin de
//! hilo, `exit()`, `fork`, `gettid`, `pthread_rwlock_*` y `pthread_*schedparam`, en lugar de los de LLVM libc 22.1.8.
//!
//! **Se monta sobre midlanx-core** ([`nucleo`]): los hilos y el heap son los suyos, los mismos que usa el Rust de Midland.
//! Acá quedan las reglas de C y POSIX. Lo usan los que vienen escritos contra la libc (Mesa, libc++ y el runtime de
//! Swift); el Rust de Midland no usa la libc (RFC 0001 §10).
//!
//! **Todo anda igual en cualquier hilo con el TLS armado según el ABI de ELF x86_64**: el principal, que arranca el `crt1`
//! de LLVM, y los de midlanx-core, creados desde C o desde Rust. Lo que en LLVM pasa por su registro privado `self`
//! (`identifier.h:24-39`, `thread.cpp:156-166`) acá no:
//! - `gettid` va directo al kernel;
//! - `pthread_self` devuelve el handle de quien creó el hilo ([`hilos`]); `pthread_equal` compara handles;
//! - el fin de hilo corre los destructores sin `self.attrib`: en el principal, desde la lista de fin de hilo de LLVM (nos
//!   registramos una vez); en los demás, desde el gancho `midland_guest_thread_exit`, que llama midlanx-core.
//!
//! Lo que LLVM libc hace mal, medido (`docs/medidas/rfc/midland-scudo-tsd.txt` y
//! `midland-tsd-auditoria.txt`):
//! - corre los destructores de los datos por thread una sola pasada (`thread.cpp:156-164`); POSIX
//!   los repite hasta `PTHREAD_DESTRUCTOR_ITERATIONS` (4);
//! - `exit()` corre esos destructores (`exit.cpp:35-39`), y POSIX dice que no: Swift Concurrency
//!   muere con SIGILL al salir;
//! - `exit()` no vacía los streams (C11 7.22.4.4; ahora los vacía todos, con la lista de
//!   `libc/patches/llvm/0003`);
//! - `pthread_key_delete` deja ver valores viejos si la clave se vuelve a crear.
//!
//! Cómo se engancha: estos símbolos de C se definen acá y entran en
//! `libmidland-c.a`, que se enlaza antes que `libc.a` y gana. El objeto se arma con `ld -r` y deja
//! globales sólo los símbolos de `exports.txt`: así el Rust de la isla no choca con el Rust de una
//! app en el mismo binario (core, `panic_handler`).
#![no_std]
#![feature(thread_local)]

mod abi;
mod hilos;
mod memoria;
mod nucleo;
mod otros;
mod rwlock;
mod salida;
mod sched;
mod spin;
mod sys;

use core::ffi::c_void;
use midland_uapi::consts;
use core::sync::atomic::{AtomicBool, AtomicPtr, AtomicU32, Ordering};

/// `_POSIX_THREAD_KEYS_MAX`, el mínimo de POSIX: el TLS de cada thread queda chico (128 × 16 B).
/// Un programa que pida más recibe `EAGAIN`, no una falla silenciosa.
const KEYS: usize = 128;
/// `PTHREAD_DESTRUCTOR_ITERATIONS` de POSIX.
const ITERATIONS: usize = 4;
/// Tope de vueltas del fin de hilo, contra destructores que se vuelven a registrar para siempre.
const MAX_RUNS: u32 = 64;

const EINVAL: i32 = consts::EINVAL as i32;
const EAGAIN: i32 = consts::EAGAIN as i32;
const ENOMEM: i32 = consts::ENOMEM as i32;
// Los valores de C11 en el header de LLVM libc (threads.h): thrd_success no es 0.
const THRD_SUCCESS: i32 = 4;
const THRD_ERROR: i32 = 6;

type Dtor = unsafe extern "C" fn(*mut c_void);

/// Una clave. `seq` par = libre, impar = en uso; cambia en cada create y delete, y así un valor
/// guardado con una clave borrada deja de valer aunque la clave se vuelva a crear en el mismo lugar.
struct Key {
    seq: AtomicU32,
    dtor: AtomicPtr<c_void>,
}
static KEY_TABLE: [Key; KEYS] = [const { Key { seq: AtomicU32::new(0), dtor: AtomicPtr::new(core::ptr::null_mut()) } }; KEYS];
/// create y delete son raros y van bajo un lock: el destructor se guarda antes de publicar `seq`, y
/// ninguna clave queda con el destructor de otra.
static KEYS_LOCK: AtomicBool = AtomicBool::new(false);

struct KeysGuard;
impl KeysGuard {
    fn lock() -> Self {
        while KEYS_LOCK.compare_exchange_weak(false, true, Ordering::Acquire, Ordering::Relaxed).is_err() {
            core::hint::spin_loop();
        }
        KeysGuard
    }
}
impl Drop for KeysGuard {
    fn drop(&mut self) {
        KEYS_LOCK.store(false, Ordering::Release);
    }
}

#[derive(Clone, Copy)]
struct Slot {
    value: *mut c_void,
    seq: u32,
}

/// El estado por thread. Es `thread_local` de la isla (TLS de ELF): vale en cualquier hilo cuyo
/// TLS esté armado según el ABI. Su dirección es también el handle de `pthread_self` en los hilos de Rust de Midland
/// ([`hilos`]).
#[repr(C, align(16))]
pub(crate) struct PerThread {
    /// "MIDLAND!" (contrato v2.1 §4): el handle de un hilo de Rust de Midland apunta acá, y así se lo
    /// reconoce comparando exacto (el primer u64 del `ThreadAttributes` de LLVM es su `detach_state`
    /// de 32 bits y relleno: nunca vale esto).
    pub(crate) mark: u64,
    values: [Slot; KEYS],
    /// Nuestro fin de hilo está en la lista de fin de hilo de LLVM (sólo en el principal).
    llvm_registered: bool,
    /// Adentro del fin de hilo: lo que registren los destructores lo ve la vuelta siguiente.
    running: bool,
    in_exit: bool,
    runs: u32,
    /// El gancho ya corrió (contrato: idempotente).
    finished: bool,
    /// Los `thread_local` de C++ de este hilo ya corrieron por última vez: uno nuevo no va a correr.
    cxx_drained: bool,
    /// El tid de este hilo, para `pthread_*schedparam` sobre un handle propio (lo llena
    /// `pthread_self` en los hilos de Rust de Midland). 0 = todavía no.
    pub(crate) tid: i32,
    /// Caché del tid para el dueño de un rwlock (sólo lo usa [`rwlock`]). 0 = todavía no.
    pub(crate) rw_tid: i32,
}

#[thread_local]
static mut THREAD: PerThread = PerThread {
    mark: hilos::MIDLAND_MARK,
    values: [Slot { value: core::ptr::null_mut(), seq: 0 }; KEYS],
    llvm_registered: false,
    running: false,
    in_exit: false,
    runs: 0,
    finished: false,
    cxx_drained: false,
    tid: 0,
    rw_tid: 0,
};

pub(crate) fn this_thread() -> &'static mut PerThread {
    // SAFETY: cada thread tiene su copia, y nadie más la toca.
    unsafe { &mut *core::ptr::addr_of_mut!(THREAD) }
}

/// El gestor de fin de hilo de LLVM (`thread.cpp:108-148`): ahí registra libc++abi los destructores
/// `thread_local` de C++ (`__cxa_thread_atexit` → `__cxa_thread_atexit_impl`). Es una variable TLS
/// (`atexit_callback_mgr`), así que existe en cualquier hilo con el TLS armado. LLVM lo vacía por
/// `call_atexit_callbacks(self.attrib)` (`thread.cpp:156-157`), que en un hilo de Midland desreferencia
/// nulo; acá se llega por dos funciones suyas, sin `self` ni offsets:
/// `internal::get_thread_atexit_callback_mgr()` (el puntero a su TLS; crt1.o la usa) y
/// `ThreadAtExitCallbackMgr::call()` (símbolo débil exportado de `thread.cpp.o`; vacía la lista,
/// también lo que se agregue mientras corre: `while (!empty)`, `thread.cpp:125-134`).
#[repr(C)]
struct LlvmMgr {
    _opaco: [u8; 0],
}

unsafe extern "C" {
    /// La lista de fin de hilo de LLVM (`thread.cpp:145-148`): sólo usa su TLS, sin `self`.
    fn __cxa_thread_atexit_impl(f: Dtor, obj: *mut c_void, dso: *mut c_void) -> i32;
    #[link_name = "_ZN19__llvm_libc_22_1_8_8internal30get_thread_atexit_callback_mgrEv"]
    fn llvm_mgr() -> *mut LlvmMgr;
    #[link_name = "_ZN19__llvm_libc_22_1_8_23ThreadAtExitCallbackMgr4callEv"]
    fn llvm_mgr_call(this: *mut LlvmMgr);
    fn __cxa_finalize(dso: *mut c_void);
    /// El vaciado de todos los streams al salir (`libc/patches/llvm/0003`, `File::flush_all_at_exit`):
    /// stdout, stderr y la lista de los abiertos con `fopen`/`fdopen`/`fopencookie`, sin esperar nunca
    /// el lock de un `FILE` que tenga otro hilo. Es el mismo gancho que llama el `exit()` de LLVM
    /// (`0004`). Si una LLVM sin los parches no lo define, el enlace falla (ruidoso, regla 5).
    fn __llvm_libc_stdio_exit();
}

/// En el principal, la primera vez que hay algo que destruir, nos anotamos en la lista de fin de hilo de LLVM: su
/// `thread_exit` la corre (`linux/thread.cpp:496`) y ahí corremos lo nuestro. En los demás, el fin de hilo es el gancho.
fn ensure_registered() -> bool {
    let t = this_thread();
    // Un valor puesto en un atexit o en un destructor estático después de exit() no tiene destructor que correr (POSIX).
    if t.llvm_registered || t.running || t.cxx_drained || t.in_exit || hilos::is_midland_thread() {
        return true;
    }
    // SAFETY: registro en la lista de fin de thread de LLVM libc.
    if unsafe { __cxa_thread_atexit_impl(llvm_thread_end, core::ptr::null_mut(), core::ptr::null_mut()) } != 0 {
        return false;
    }
    this_thread().llvm_registered = true;
    true
}

unsafe extern "C" fn llvm_thread_end(_: *mut c_void) {
    this_thread().llvm_registered = false;
    let tsd = !this_thread().in_exit;
    finish_thread(tsd);
}

/// Vacía el gestor de C++ de LLVM de este hilo: los `thread_local`, en orden inverso al registro. Se puede llamar más de
/// una vez: `libc/patches/llvm/0005` hace que `call()` suelte su lock al volver.
fn run_cxx() {
    // SAFETY: el gestor es la variable TLS de este hilo; call() lo vacía.
    unsafe { llvm_mgr_call(llvm_mgr()) };
}

/// `__cxa_thread_atexit` (ABI de C++ Itanium), el que llama el código que genera el compilador
/// para un `thread_local` con destructor. Reemplaza al de libc++abi (`cxa_thread_atexit.cpp`), que
/// sólo lo pasa a `__cxa_thread_atexit_impl` de LLVM, y hace lo mismo, salvo cuando los de este hilo ya corrieron por
/// última vez (terminó el fin de hilo, o en `exit`): ahí no va a correr nunca, y se avisa por stderr (contrato v2.1
/// §3). `__cxa_thread_atexit_impl` no se toca (contrato v2 §3).
#[unsafe(no_mangle)]
pub unsafe extern "C" fn __cxa_thread_atexit(f: Dtor, obj: *mut c_void, dso: *mut c_void) -> i32 {
    if this_thread().cxx_drained {
        sys::warn("libc-rt: thread_local de C++ registrado después del fin de hilo: su destructor no va a correr\n");
        return 0;
    }
    unsafe { __cxa_thread_atexit_impl(f, obj, dso) }
}

/// Una pasada de los datos por thread: el destructor de cada valor no nulo. Devuelve si corrió
/// alguno.
fn run_tsd_pass() -> bool {
    let mut any = false;
    {
        for k in 0..KEYS {
            let s = KEY_TABLE[k].seq.load(Ordering::Acquire);
            let d = KEY_TABLE[k].dtor.load(Ordering::Acquire);
            let slot = this_thread().values[k];
            if s & 1 == 0 || slot.seq != s || slot.value.is_null() || d.is_null() {
                continue;
            }
            if KEY_TABLE[k].seq.load(Ordering::Acquire) != s {
                continue; // la borraron mientras tanto
            }
            this_thread().values[k].value = core::ptr::null_mut();
            // SAFETY: d es el destructor que guardó pthread_key_create para esta clave.
            let dtor: Dtor = unsafe { core::mem::transmute(d) };
            unsafe { dtor(slot.value) };
            any = true;
        }
    }
    any
}

/// El fin de hilo de la isla, en el orden de glibc: los `thread_local` de C++ (el gestor de LLVM,
/// vaciado entero), después una pasada de los datos por thread (si `tsd`), y otra vuelta mientras una
/// pasada corra algo (sus destructores pueden registrar `thread_local` nuevos o poner valores).
/// Los datos por thread tienen hasta `ITERATIONS` pasadas por recorrido (POSIX); las vueltas, hasta
/// `MAX_RUNS` por hilo. En el principal, un valor puesto después de un recorrido (por un `thread_local`
/// que corre más tarde en la lista de LLVM) abre un recorrido nuevo con sus 4 pasadas.
pub(crate) fn finish_thread(tsd: bool) {
    let t = this_thread();
    if t.running {
        return;
    }
    t.running = true;
    let mut tsd_passes = 0;
    while this_thread().runs < MAX_RUNS {
        this_thread().runs += 1;
        // En el principal, los thread_local los vacía LLVM (estamos adentro de su call()).
        if hilos::is_midland_thread() {
            run_cxx();
        }
        let mut b = false;
        if tsd && tsd_passes < ITERATIONS {
            b = run_tsd_pass();
            if b {
                tsd_passes += 1;
            }
        }
        if !b {
            break; // la pasada no corrió nada
        }
    }
    this_thread().running = false;
}

/// El gancho de fin de hilo (RFC 0001 §11, paso 3; contrato v1): midlanx-core lo llama sobre el hilo que termina, lo haya
/// creado C o Rust, antes de liberar su TLS y su pila. Corre los destructores de C++ y los de los datos por thread.
/// Idempotente por hilo: la segunda vez no corre nada.
#[unsafe(no_mangle)]
pub extern "C" fn midland_guest_thread_exit() {
    if this_thread().finished {
        return;
    }
    finish_thread(true);
    this_thread().finished = true;
    this_thread().cxx_drained = true;
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_key_create(key: *mut u32, dtor: Option<Dtor>) -> i32 {
    let _g = KeysGuard::lock();
    for (k, slot) in KEY_TABLE.iter().enumerate() {
        let s = slot.seq.load(Ordering::Relaxed);
        if s & 1 != 0 {
            continue;
        }
        slot.dtor.store(dtor.map_or(core::ptr::null_mut(), |f| f as *mut c_void), Ordering::Relaxed);
        slot.seq.store(s.wrapping_add(1), Ordering::Release);
        unsafe { *key = k as u32 };
        return 0;
    }
    EAGAIN
}

#[unsafe(no_mangle)]
pub extern "C" fn pthread_key_delete(key: u32) -> i32 {
    let Some(slot) = KEY_TABLE.get(key as usize) else { return EINVAL };
    let _g = KeysGuard::lock();
    let s = slot.seq.load(Ordering::Relaxed);
    if s & 1 == 0 {
        return EINVAL;
    }
    slot.seq.store(s.wrapping_add(1), Ordering::Release);
    slot.dtor.store(core::ptr::null_mut(), Ordering::Relaxed);
    0
}

#[unsafe(no_mangle)]
pub extern "C" fn pthread_getspecific(key: u32) -> *mut c_void {
    let Some(slot) = KEY_TABLE.get(key as usize) else { return core::ptr::null_mut() };
    let s = slot.seq.load(Ordering::Acquire);
    let v = this_thread().values[key as usize];
    if s & 1 != 0 && v.seq == s { v.value } else { core::ptr::null_mut() }
}

#[unsafe(no_mangle)]
pub extern "C" fn pthread_setspecific(key: u32, value: *const c_void) -> i32 {
    let Some(slot) = KEY_TABLE.get(key as usize) else { return EINVAL };
    let s = slot.seq.load(Ordering::Acquire);
    if s & 1 == 0 {
        return EINVAL;
    }
    if !value.is_null() && !ensure_registered() {
        return ENOMEM;
    }
    this_thread().values[key as usize] = Slot { value: value as *mut c_void, seq: s };
    0
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn tss_create(key: *mut u32, dtor: Option<Dtor>) -> i32 {
    if unsafe { pthread_key_create(key, dtor) } == 0 { THRD_SUCCESS } else { THRD_ERROR }
}
#[unsafe(no_mangle)]
pub extern "C" fn tss_delete(key: u32) -> i32 {
    if pthread_key_delete(key) == 0 { THRD_SUCCESS } else { THRD_ERROR }
}
#[unsafe(no_mangle)]
pub extern "C" fn tss_get(key: u32) -> *mut c_void {
    pthread_getspecific(key)
}
#[unsafe(no_mangle)]
pub extern "C" fn tss_set(key: u32, value: *mut c_void) -> i32 {
    if pthread_setspecific(key, value) == 0 { THRD_SUCCESS } else { THRD_ERROR }
}

/// `exit()` de C (contrato v2 §4): los destructores `thread_local` de C++ del hilo que llama (el
/// gestor de LLVM, sin pasar por su `self`), `__cxa_finalize` (atexit), vaciar **todos** los streams
/// abiertos (C11 7.22.4.4: los estándar y los de `fopen`, `fdopen` y `fopencookie`, por la lista de
/// `libc/patches/llvm/0003`) y `exit_group`; sin los destructores de los datos por thread (POSIX). No
/// pasa por `__cxa_thread_finalize` de LLVM (`thread.cpp:166`), que desreferencia `self.attrib`: así
/// anda también en un hilo que LLVM no creó. El vaciado no espera el lock de un `FILE` que tenga otro
/// hilo (lo vacía sin el lock, como `_IO_cleanup` de glibc): `exit` no se cuelga por un hilo trabado.
#[unsafe(no_mangle)]
pub extern "C" fn exit(status: i32) -> ! {
    this_thread().in_exit = true;
    run_cxx();
    this_thread().cxx_drained = true;
    unsafe {
        __cxa_finalize(core::ptr::null_mut());
        __llvm_libc_stdio_exit();
    }
    sys::exit_group(status)
}

/// El nombre con el que el crt1 de LLVM libc 22.1.8 llama a exit (`nm crt1.o`). Si una versión
/// nueva lo cambia, entra el `exit.cpp.o` de LLVM, que define `exit` de nuevo, y lld falla por
/// símbolo duplicado: falla ruidosa (regla 5).
#[unsafe(export_name = "_ZN19__llvm_libc_22_1_8_4exitEi")]
pub extern "C" fn llvm_crt1_exit(status: i32) -> ! {
    exit(status)
}

#[panic_handler]
fn panic(_: &core::panic::PanicInfo) -> ! {
    sys::exit_group(134)
}
