//! Los hilos de C: `pthread_create`/`thrd_create`, join, detach y exit, quién es el hilo, y `fork`.
//!
//! **Los crea midlanx-core** ([`crate::nucleo`]), no LLVM: la pila, el TLS y el fin de hilo son los mismos que los de un
//! hilo de Rust de Midland. De LLVM queda un solo hilo, el principal, que arma su `crt1`.
//!
//! **Los tres hilos que puede haber**, y su handle (`pthread_t` es un struct con un puntero):
//! - el principal: el handle de LLVM, la primera palabra de su variable TLS `self`;
//! - uno creado acá: el `RawThread` de midlanx-core, que empieza con la marca "MIDTHRD!";
//! - uno de Rust de Midland (`midlanx_core::thread::spawn`): `{__attrib = &PerThread}`, un bloque en su TLS que empieza
//!   con la marca "MIDLAND!" (contrato v2.1 §4). Es de Rust: desde C no se le puede hacer join ni detach (`EINVAL`), ni
//!   terminar con `pthread_exit`. No vale después de su join.
//!
//! Los dos últimos tienen "MIDLAND!" en `%fs:0x10` (contrato v2 §2); en el principal esa palabra es 0.
//!
//! **Lo privado de LLVM que usa la isla:** 6 símbolos C++ con la versión en el nombre (si cambian, el enlace falla):
//! `thread_exit` (sólo para el principal), `invoke_{prepare,parent,child}_callbacks`,
//! `internal::get_thread_atexit_callback_mgr` y `ThreadAtExitCallbackMgr::call`; y la variable TLS `self`, cuyo layout
//! `{attrib}` vigila el test `llvm_layout`. Ningún offset de `ThreadAttributes`.

use crate::abi::{PthreadAttr, TASK_COMM_LEN};
use crate::nucleo::{self, RawAttr, RawThread};
use crate::{memoria, sys};
use core::ffi::{c_char, c_void};
use midland_uapi::{consts, raw};

unsafe extern "C" {
    /// `LIBC_NAMESPACE::self` (`thread.h:234`): `thread_local Thread self`, con `Thread = {attrib}`.
    /// Es lo que devuelven el `pthread_self` y el `thrd_current` de LLVM (`pthread_self.cpp:24`,
    /// `thrd_current.cpp:23`); la isla los reemplaza a los dos (Q2), así que lee la variable.
    #[thread_local]
    #[link_name = "_ZN19__llvm_libc_22_1_8_4selfE"]
    static LLVM_SELF: *mut c_void;

    /// `LIBC_NAMESPACE::thread_exit(ThreadReturnValue, ThreadStyle)` (`thread.h:237`,
    /// `linux/thread.cpp:485-519`). `ThreadReturnValue` es una unión de 8 bytes (`void *` o `int`),
    /// trivialmente copiable: va en un registro; `ThreadStyle::POSIX` = 1 (`thread.h:60`).
    #[link_name = "_ZN19__llvm_libc_22_1_8_11thread_exitENS_17ThreadReturnValueENS_11ThreadStyleE"]
    fn llvm_thread_exit(retval: *mut c_void, style: u8) -> !;

    /// La lista de `pthread_atfork` de LLVM (`fork_callbacks.cpp:83-91`): `fork` la corre por acá.
    #[link_name = "_ZN19__llvm_libc_22_1_8_24invoke_prepare_callbacksEv"]
    fn llvm_invoke_prepare();
    #[link_name = "_ZN19__llvm_libc_22_1_8_23invoke_parent_callbacksEv"]
    fn llvm_invoke_parent();
    #[link_name = "_ZN19__llvm_libc_22_1_8_22invoke_child_callbacksEv"]
    fn llvm_invoke_child();

    fn __llvm_libc_errno() -> *mut i32;
    fn pthread_attr_init(attr: *mut PthreadAttr) -> i32;
}

/// "MIDLAND!" (contrato v2 §2), en `%fs:0x10` de un hilo de midlanx-core y al principio del bloque de la isla.
pub const MIDLAND_MARK: u64 = 0x4d49_444c_414e_4421;
const EINVAL: i32 = consts::EINVAL as i32;

const THREAD_STYLE_POSIX: u8 = 1;
const THRD_SUCCESS: i32 = 4;
const THRD_ERROR: i32 = 6;
const THRD_NOMEM: i32 = 7;
const EAGAIN: i32 = consts::EAGAIN as i32;
// Los de pthread.h de LLVM libc; `hilos` y `kernel_stack` los usan por el header.
const PTHREAD_CREATE_JOINABLE: i32 = 0;
const PTHREAD_CREATE_DETACHED: i32 = 1;
const PTHREAD_STACK_MIN: usize = 1 << 14;
const ERANGE: i32 = consts::ERANGE as i32;

/// `pthread_t` de LLVM libc (`__thread_type`): un struct con un puntero.
#[repr(C)]
#[derive(Clone, Copy, PartialEq, Eq)]
pub struct PthreadT {
    pub attrib: *mut c_void,
}

/// ¿Este hilo lo creó midlanx-core, desde Rust o desde C? (la marca en `%fs:0x10`). Si no, es el principal.
#[inline]
pub fn is_midland_thread() -> bool {
    let w: u64;
    // SAFETY: %fs apunta al TCB de cualquier hilo con el TLS armado según el ABI; 0x10 está dentro
    // de la parte que reservan los dos (LLVM pone ahí 0).
    unsafe { core::arch::asm!("mov {}, qword ptr fs:[0x10]", out(reg) w, options(nostack, readonly, preserves_flags)) };
    w == MIDLAND_MARK
}

/// El handle de la isla de este hilo de Midland.
fn own_handle() -> *mut c_void {
    let t = crate::this_thread();
    if t.tid == 0 {
        t.tid = sys::gettid();
    }
    t as *mut crate::PerThread as *mut c_void
}

/// De quién es un `pthread_t`.
pub enum Handle {
    Nulo,
    Principal,
    /// Un hilo de C, creado por [`pthread_create`] o [`thrd_create`].
    C(*mut RawThread),
    /// Un hilo de Rust de Midland.
    Rust(*mut crate::PerThread),
}

/// Se reconoce por la marca exacta al principio de lo que apunta.
pub fn de_quien(h: PthreadT) -> Handle {
    if h.attrib.is_null() {
        return Handle::Nulo;
    }
    // SAFETY: un pthread_t válido apunta a un RawThread, a un PerThread o al ThreadAttributes del principal; los tres
    // tienen al menos 8 bytes legibles al principio.
    match unsafe { (h.attrib as *const u64).read_volatile() } {
        nucleo::RAW_MAGIC => Handle::C(h.attrib as *mut RawThread),
        MIDLAND_MARK => Handle::Rust(h.attrib as *mut crate::PerThread),
        _ => Handle::Principal,
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn gettid() -> i32 {
    sys::gettid()
}

/// El handle del principal (el `self.attrib` de LLVM). Sólo vale en el principal.
fn llvm_handle_actual() -> PthreadT {
    // SAFETY: variable TLS de LLVM; en el principal la llenó su arranque.
    PthreadT { attrib: unsafe { core::ptr::addr_of!(LLVM_SELF).read() } }
}

#[unsafe(no_mangle)]
pub extern "C" fn pthread_self() -> PthreadT {
    if !is_midland_thread() {
        return llvm_handle_actual();
    }
    // SAFETY: sólo mira el Tcb del hilo actual.
    let c = unsafe { nucleo::midlanx_thread_self() };
    PthreadT { attrib: if c.is_null() { own_handle() } else { c as *mut c_void } }
}

/// `thrd_current` (Q2): el mismo handle que `pthread_self`. Mesa lo usa (HAVE_THRD_CREATE;
/// `u_thread.h:91,107,112`): con el de LLVM, en un hilo de Midland daba `{NULL}` y dos hilos de Midland
/// distintos resultaban "iguales".
#[unsafe(no_mangle)]
pub extern "C" fn thrd_current() -> PthreadT {
    pthread_self()
}

#[unsafe(no_mangle)]
pub extern "C" fn pthread_equal(a: PthreadT, b: PthreadT) -> i32 {
    (a.attrib == b.attrib) as i32
}

// ---- crear, terminar, esperar y soltar ----

/// Crea el hilo con los atributos de C. Devuelve el errno de midlanx-core (`ENOMEM` si no hay memoria).
///
/// # Safety
/// `th` se puede escribir y `attr`, si no es nulo, es un `pthread_attr_t` iniciado.
unsafe fn crear(
    th: *mut PthreadT,
    attr: *const PthreadAttr,
    f: extern "C" fn(*mut c_void) -> *mut c_void,
    arg: *mut c_void,
) -> i32 {
    let mut a = PthreadAttr { detachstate: 0, stack: core::ptr::null_mut(), stacksize: 0, guardsize: 0 };
    // SAFETY: los valores por omisión son los de `pthread_attr_init` de LLVM, los mismos que ve el programa.
    unsafe {
        if attr.is_null() {
            pthread_attr_init(&mut a);
        } else {
            a = *attr;
        }
    }
    if a.stacksize < PTHREAD_STACK_MIN || !matches!(a.detachstate, PTHREAD_CREATE_JOINABLE | PTHREAD_CREATE_DETACHED) {
        return EINVAL;
    }
    let raw = RawAttr {
        stack: a.stack,
        stack_size: a.stacksize,
        guard_size: a.guardsize,
        detached: (a.detachstate == PTHREAD_CREATE_DETACHED) as i32,
    };
    // SAFETY: `PthreadT` es un struct con un puntero: el handle se escribe ahí antes de que el hilo arranque.
    unsafe { nucleo::midlanx_thread_create(th as *mut *mut RawThread, &raw, f, arg) }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_create(
    th: *mut PthreadT,
    attr: *const PthreadAttr,
    f: extern "C" fn(*mut c_void) -> *mut c_void,
    arg: *mut c_void,
) -> i32 {
    match unsafe { crear(th, attr, f, arg) } {
        0 => 0,
        EINVAL => EINVAL,
        _ => EAGAIN, // POSIX: faltan recursos
    }
}

/// `pthread_exit`: en un hilo de C, el fin de hilo de midlanx-core (el gancho corre los destructores y el join recibe
/// `retval`). En el principal, el de LLVM: corre su lista de fin de hilo, donde estamos anotados, y termina sólo ese
/// hilo.
#[unsafe(no_mangle)]
pub extern "C" fn pthread_exit(retval: *mut c_void) -> ! {
    // SAFETY: `midlanx_thread_exit` sólo en un hilo que creó `midlanx_thread_create`; el de LLVM, sólo en el principal.
    unsafe {
        if !nucleo::midlanx_thread_self().is_null() {
            nucleo::midlanx_thread_exit(retval)
        }
        if is_midland_thread() {
            midland_no();
        }
        llvm_thread_exit(retval, THREAD_STYLE_POSIX)
    }
}

/// Contrato v2 §4: en v0, un hilo de Rust de Midland no termina por `pthread_exit` ni `thrd_exit` (su join espera el
/// resultado de la función, y sin unwinding no correrían los `Drop` de su pila).
fn midland_no() -> ! {
    sys::die("libc-rt: pthread_exit/thrd_exit en un hilo de Midland: no permitido en v0 (contrato del gancho v2 §4)\n")
}

/// `pthread_join`. `EINVAL` para un hilo de Rust (lo espera su `JoinHandle`) y para el principal, que LLVM arranca
/// soltado.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_join(t: PthreadT, retval: *mut *mut c_void) -> i32 {
    match de_quien(t) {
        Handle::C(r) => unsafe { nucleo::midlanx_thread_join(r, retval) },
        _ => EINVAL,
    }
}

/// `pthread_detach`. Soltar el principal no hace nada: ya nadie lo espera.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_detach(t: PthreadT) -> i32 {
    match de_quien(t) {
        Handle::C(r) => unsafe { nucleo::midlanx_thread_detach(r) },
        Handle::Principal => 0,
        _ => EINVAL,
    }
}

// ---- C11: los mismos hilos; la función devuelve int ----

struct ArranqueC11 {
    f: extern "C" fn(*mut c_void) -> i32,
    arg: *mut c_void,
}

extern "C" fn entrada_c11(p: *mut c_void) -> *mut c_void {
    // SAFETY: es el bloque que pidió `thrd_create`, y desde acá es de este hilo.
    let a = unsafe { (p as *mut ArranqueC11).read() };
    unsafe { memoria::free(p) };
    (a.f)(a.arg) as u32 as usize as *mut c_void
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn thrd_create(
    th: *mut PthreadT,
    f: extern "C" fn(*mut c_void) -> i32,
    arg: *mut c_void,
) -> i32 {
    let p = memoria::malloc(size_of::<ArranqueC11>()) as *mut ArranqueC11;
    if p.is_null() {
        return THRD_NOMEM;
    }
    unsafe { p.write(ArranqueC11 { f, arg }) };
    match unsafe { crear(th, core::ptr::null(), entrada_c11, p as *mut c_void) } {
        0 => THRD_SUCCESS,
        e => {
            unsafe { memoria::free(p as *mut c_void) };
            if e == consts::ENOMEM as i32 { THRD_NOMEM } else { THRD_ERROR }
        }
    }
}
#[unsafe(no_mangle)]
pub extern "C" fn thrd_equal(a: PthreadT, b: PthreadT) -> i32 {
    pthread_equal(a, b)
}
#[unsafe(no_mangle)]
pub extern "C" fn thrd_exit(res: i32) -> ! {
    pthread_exit(res as u32 as usize as *mut c_void)
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn thrd_join(t: PthreadT, res: *mut i32) -> i32 {
    let mut rv: *mut c_void = core::ptr::null_mut();
    if unsafe { pthread_join(t, &mut rv) } != 0 {
        return THRD_ERROR;
    }
    if !res.is_null() {
        unsafe { *res = rv as usize as u32 as i32 };
    }
    THRD_SUCCESS
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn thrd_detach(t: PthreadT) -> i32 {
    if unsafe { pthread_detach(t) } == 0 { THRD_SUCCESS } else { THRD_ERROR }
}

// ---- el nombre del hilo (Mesa: u_thread.c:101) ----


/// "/proc/self/task/<tid>/comm\0" en `buf`.
fn comm_path(tid: i32, buf: &mut [u8; 48]) {
    let pre = b"/proc/self/task/";
    buf[..pre.len()].copy_from_slice(pre);
    let mut n = pre.len();
    let mut d = [0u8; 12];
    let mut k = 0;
    let mut v = tid as u32;
    loop {
        d[k] = b'0' + (v % 10) as u8;
        k += 1;
        v /= 10;
        if v == 0 {
            break;
        }
    }
    while k > 0 {
        k -= 1;
        buf[n] = d[k];
        n += 1;
    }
    for &c in b"/comm\0" {
        buf[n] = c;
        n += 1;
    }
}

use crate::sys::errno_de as neg;

#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_setname_np(t: PthreadT, name: *const c_char) -> i32 {
    let mut len = 0;
    while unsafe { *name.add(len) } != 0 {
        len += 1;
    }
    if len >= TASK_COMM_LEN {
        return ERANGE;
    }
    if t == pthread_self() {
        return neg(unsafe { raw::prctl(consts::PR_SET_NAME as i32, name as u64, 0, 0, 0) });
    }
    let tid = match crate::sched::tid_of(t) {
        Ok(x) => x,
        Err(e) => return e,
    };
    let mut p = [0u8; 48];
    comm_path(tid, &mut p);
    let fd = unsafe { raw::openat(consts::AT_FDCWD, p.as_ptr(), (consts::O_WRONLY | consts::O_CLOEXEC) as i32, 0) };
    if fd < 0 {
        return neg(fd);
    }
    let w = unsafe { raw::write(fd as u32, name as *const u8, len as u64) };
    unsafe { raw::close(fd as u32) };
    if w < 0 { neg(w) } else if w as usize != len { consts::EIO as i32 } else { 0 }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_getname_np(t: PthreadT, buf: *mut c_char, size: usize) -> i32 {
    if size < TASK_COMM_LEN {
        return ERANGE;
    }
    let mut tmp = [0u8; TASK_COMM_LEN + 1];
    if t == pthread_self() {
        let r = neg(unsafe { raw::prctl(consts::PR_GET_NAME as i32, tmp.as_mut_ptr() as u64, 0, 0, 0) });
        if r != 0 {
            return r;
        }
    } else {
        let tid = match crate::sched::tid_of(t) {
            Ok(x) => x,
            Err(e) => return e,
        };
        let mut p = [0u8; 48];
        comm_path(tid, &mut p);
        let fd = unsafe { raw::openat(consts::AT_FDCWD, p.as_ptr(), (consts::O_RDONLY | consts::O_CLOEXEC) as i32, 0) };
        if fd < 0 {
            return neg(fd);
        }
        let n = unsafe { raw::read(fd as u32, tmp.as_mut_ptr(), TASK_COMM_LEN as u64) };
        unsafe { raw::close(fd as u32) };
        if n < 0 {
            return neg(n);
        }
        let mut n = n as usize;
        if n > 0 && tmp[n - 1] == b'\n' {
            n -= 1;
        }
        tmp[n] = 0;
    }
    let mut i = 0;
    while i < TASK_COMM_LEN && tmp[i] != 0 {
        unsafe { *buf.add(i) = tmp[i] as c_char };
        i += 1;
    }
    unsafe { *buf.add(i) = 0 };
    0
}

// ---- fork ----

/// `fork`: el de LLVM escribe el tid en su `self`, que en un hilo que no creó LLVM es nulo. Acá: la lista de
/// `pthread_atfork` de LLVM (por sus funciones, sin tocar su estructura), los locks del malloc y el de las claves, para
/// que el hijo no los herede tomados por un hilo que no existe, y la syscall. En el hijo, los cachés de tid en cero.
#[unsafe(no_mangle)]
pub extern "C" fn fork() -> i32 {
    unsafe { llvm_invoke_prepare() };
    let claves = crate::KeysGuard::lock();
    unsafe { nucleo::midlanx_fork_prepare() };
    let r = unsafe { raw::fork() };
    if r == 0 {
        unsafe { nucleo::midlanx_fork_child() };
        drop(claves);
        let t = crate::this_thread();
        t.tid = 0;
        t.rw_tid = 0;
        unsafe { llvm_invoke_child() };
        return 0;
    }
    unsafe { nucleo::midlanx_fork_parent() };
    drop(claves);
    unsafe { llvm_invoke_parent() };
    if r < 0 {
        unsafe { *__llvm_libc_errno() = -r as i32 };
        return -1;
    }
    r as i32
}
