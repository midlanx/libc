//! Quién es el hilo: `gettid`, `pthread_self`, `pthread_equal` y `pthread_exit`, sin depender de
//! que el hilo lo haya creado LLVM (RFC 0001 §11, paso 2).
//!
//! **Cómo se distingue un hilo de Midland de uno de LLVM** (contrato v2 §2): midland-kernel escribe
//! en su Tcb `%fs:0x10 = 0x4d49444c414e4421` ("MIDLAND!"). En un hilo de LLVM esa palabra es 0 (su
//! TCB es el self-pointer en `%fs:0` y el canario en `%fs:0x28`; `tls.cpp:29-82`). Para ESTO no se lee
//! nada privado de LLVM.
//!
//! **Lo privado de LLVM que sí usa la isla** (contrato v2.3, Q3), todo vigilado por tests que fallan
//! ruidoso si cambia con otra versión de LLVM:
//! - 9 símbolos C++ con la versión en el nombre (si cambian, el enlace falla por símbolo indefinido):
//!   `thread_exit`, `Thread::join`, `Thread::detach`, `invoke_{prepare,parent,child}_callbacks`,
//!   `internal::get_thread_atexit_callback_mgr`, `ThreadAtExitCallbackMgr::call` y la variable TLS `self`;
//! - un offset, `ThreadAttributes::tid` = 0x34 (el tid de OTRO hilo de LLVM; `llvm_layout`);
//! - el layout `Thread = {attrib}` de `self` (`llvm_layout`);
//! - el comportamiento de `call()`: vuelve con su mutex tomado (`hilos` caso 16 lo vigila).
//!
//! **Los handles.** En un hilo de LLVM, `pthread_self` y `thrd_current` devuelven el de LLVM sin
//! cambios: la primera palabra de su `self` (lo mismo que sus `pthread_self`/`thrd_current`, que no
//! pueden quedar enlazados: definen el mismo nombre de C). En un hilo de Midland, el de la isla
//! (contrato v2.1 §4): `{__attrib = &PerThread}`, un bloque en el TLS de ese hilo que empieza con la
//! marca "MIDLAND!". Es único y fijo mientras el hilo viva, y **no vale después del join**: el TLS se
//! libera con la pila. `pthread_equal`/`thrd_equal` comparan los punteros. Lo que recibe un
//! `pthread_t` actúa sobre la isla, devuelve `EINVAL`/`ESRCH`, o va a LLVM sólo con handles de LLVM:
//! nunca se le pasa a LLVM un handle de Midland.

use crate::sys;
use core::ffi::{c_char, c_void};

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

    /// `int Thread::join(ThreadReturnValue &)` y `int Thread::detach()` (`linux/thread.cpp:342-370`):
    /// `this` es un `Thread` = `{attrib}` (el mismo struct que `pthread_t`, `pthread_exit.cpp`).
    #[link_name = "_ZN19__llvm_libc_22_1_8_6Thread4joinERNS_17ThreadReturnValueE"]
    fn llvm_thread_join(this: *mut PthreadT, retval: *mut *mut c_void) -> i32;
    #[link_name = "_ZN19__llvm_libc_22_1_8_6Thread6detachEv"]
    fn llvm_thread_detach(this: *mut PthreadT) -> i32;

    /// La lista de `pthread_atfork` de LLVM (`fork_callbacks.cpp:83-91`): `fork` la corre por acá.
    #[link_name = "_ZN19__llvm_libc_22_1_8_24invoke_prepare_callbacksEv"]
    fn llvm_invoke_prepare();
    #[link_name = "_ZN19__llvm_libc_22_1_8_23invoke_parent_callbacksEv"]
    fn llvm_invoke_parent();
    #[link_name = "_ZN19__llvm_libc_22_1_8_22invoke_child_callbacksEv"]
    fn llvm_invoke_child();

    fn __llvm_libc_errno() -> *mut i32;
}

/// "MIDLAND!" (contrato v2 §2), en `%fs:0x10` de un hilo de Midland y al principio del bloque de la isla.
pub const MIDLAND_MARK: u64 = 0x4d49_444c_414e_4421;
const EINVAL: i32 = 22;

const THREAD_STYLE_POSIX: u8 = 1;
const THREAD_STYLE_STDC: u8 = 2;
const THRD_SUCCESS: i32 = 4;
const THRD_ERROR: i32 = 6;
const ERANGE: i32 = 34;

/// `pthread_t` de LLVM libc (`__thread_type`): un struct con un puntero.
#[repr(C)]
#[derive(Clone, Copy, PartialEq, Eq)]
pub struct PthreadT {
    pub attrib: *mut c_void,
}

/// ¿Este hilo lo creó midland-kernel? (la marca en `%fs:0x10`).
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

/// ¿Es un handle de la isla (de un hilo de Midland vivo)? Si lo es, devuelve su `PerThread`. Se
/// reconoce por la marca exacta al principio del bloque.
pub fn own(h: PthreadT) -> Option<*mut crate::PerThread> {
    if h.attrib.is_null() {
        return None;
    }
    // SAFETY: un pthread_t válido apunta a un ThreadAttributes de LLVM o a un PerThread de la isla;
    // los dos tienen al menos 8 bytes legibles al principio.
    let m = unsafe { (h.attrib as *const u64).read_volatile() };
    if m == MIDLAND_MARK { Some(h.attrib as *mut crate::PerThread) } else { None }
}

#[unsafe(no_mangle)]
pub extern "C" fn gettid() -> i32 {
    sys::gettid()
}

/// El handle de LLVM de este hilo de LLVM (su `self.attrib`).
fn llvm_handle_actual() -> PthreadT {
    // SAFETY: variable TLS de LLVM; en un hilo de LLVM la llenó su arranque o su pthread_create.
    PthreadT { attrib: unsafe { core::ptr::addr_of!(LLVM_SELF).read() } }
}

#[unsafe(no_mangle)]
pub extern "C" fn pthread_self() -> PthreadT {
    if is_midland_thread() { PthreadT { attrib: own_handle() } } else { llvm_handle_actual() }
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

/// `pthread_exit`: en un hilo de LLVM, el de LLVM (su `thread_exit` corre su lista de fin de hilo,
/// donde estamos anotados, y libera o deja para el join su pila); en los demás, el fin de hilo de
/// la isla y `exit` del thread (quien creó el hilo libera su pila y su TLS cuando el kernel limpia el
/// tid).
#[unsafe(no_mangle)]
pub extern "C" fn pthread_exit(retval: *mut c_void) -> ! {
    if is_midland_thread() {
        midland_no();
    }
    // SAFETY: un hilo de LLVM: su self es válido.
    unsafe { llvm_thread_exit(retval, THREAD_STYLE_POSIX) }
}

/// Contrato v2 §4: en v0, un hilo de Midland no termina por `pthread_exit` ni `thrd_exit` (su join
/// espera el resultado de la función, y sin unwinding no correrían los `Drop` de su pila).
fn midland_no() -> ! {
    sys::die("libc-rt: pthread_exit/thrd_exit en un hilo de Midland: no permitido en v0 (contrato del gancho v2 §4)\n")
}

/// ¿Se le puede pasar este handle a LLVM? Sólo si no es nulo ni de la isla.
fn llvm_handle(h: PthreadT) -> bool {
    !h.attrib.is_null() && own(h).is_none()
}

/// `pthread_join`: con un handle de Midland, `EINVAL` (a un hilo de Midland lo espera midland-kernel).
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_join(t: PthreadT, retval: *mut *mut c_void) -> i32 {
    if !llvm_handle(t) {
        return EINVAL;
    }
    let mut th = t;
    let mut rv: *mut c_void = core::ptr::null_mut();
    let r = unsafe { llvm_thread_join(&mut th, &mut rv) };
    if r == 0 && !retval.is_null() {
        unsafe { *retval = rv };
    }
    r
}

#[unsafe(no_mangle)]
pub extern "C" fn pthread_detach(t: PthreadT) -> i32 {
    if !llvm_handle(t) {
        return EINVAL;
    }
    let mut th = t;
    unsafe { llvm_thread_detach(&mut th) };
    0
}

// ---- C11: los de LLVM leen su self (thrd_current.cpp, thread_exit) y Mesa los usa ----

#[unsafe(no_mangle)]
pub extern "C" fn thrd_equal(a: PthreadT, b: PthreadT) -> i32 {
    pthread_equal(a, b)
}
#[unsafe(no_mangle)]
pub extern "C" fn thrd_exit(res: i32) -> ! {
    if is_midland_thread() {
        midland_no();
    }
    // ThreadReturnValue con stdc_retval: el int en los 32 bits bajos.
    unsafe { llvm_thread_exit(res as u32 as usize as *mut c_void, THREAD_STYLE_STDC) }
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn thrd_join(t: PthreadT, res: *mut i32) -> i32 {
    if !llvm_handle(t) {
        return THRD_ERROR;
    }
    let mut th = t;
    let mut rv: *mut c_void = core::ptr::null_mut();
    if unsafe { llvm_thread_join(&mut th, &mut rv) } != 0 {
        return THRD_ERROR;
    }
    if !res.is_null() {
        unsafe { *res = rv as usize as u32 as i32 };
    }
    THRD_SUCCESS
}
#[unsafe(no_mangle)]
pub extern "C" fn thrd_detach(t: PthreadT) -> i32 {
    if !llvm_handle(t) {
        return THRD_ERROR;
    }
    let mut th = t;
    unsafe { llvm_thread_detach(&mut th) };
    THRD_SUCCESS
}

// ---- el nombre del hilo (Mesa: u_thread.c:101) ----

const PR_SET_NAME: usize = 15;
const PR_GET_NAME: usize = 16;
const SYS_PRCTL: usize = 157;
const SYS_OPENAT: usize = 257;
const SYS_READ: usize = 0;
const SYS_CLOSE: usize = 3;
const AT_FDCWD: isize = -100;
const O_RDONLY: usize = 0;
const O_WRONLY: usize = 1;
const O_CLOEXEC: usize = 0o2000000;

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

fn neg(r: isize) -> i32 {
    if (-4095..0).contains(&r) { -r as i32 } else { 0 }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_setname_np(t: PthreadT, name: *const c_char) -> i32 {
    let mut len = 0;
    while unsafe { *name.add(len) } != 0 {
        len += 1;
    }
    if len >= 16 {
        return ERANGE;
    }
    if t == pthread_self() {
        return neg(unsafe { sys::sc(SYS_PRCTL, PR_SET_NAME, name as usize, 0, 0, 0, 0) });
    }
    let tid = match crate::sched::tid_of(t) {
        Ok(x) => x,
        Err(e) => return e,
    };
    let mut p = [0u8; 48];
    comm_path(tid, &mut p);
    let fd = unsafe { sys::sc(SYS_OPENAT, AT_FDCWD as usize, p.as_ptr() as usize, O_WRONLY | O_CLOEXEC, 0, 0, 0) };
    if fd < 0 {
        return neg(fd);
    }
    let w = unsafe { sys::sc(sys::SYS_WRITE, fd as usize, name as usize, len, 0, 0, 0) };
    unsafe { sys::sc(SYS_CLOSE, fd as usize, 0, 0, 0, 0, 0) };
    if w < 0 { neg(w) } else if w as usize != len { 5 /* EIO */ } else { 0 }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_getname_np(t: PthreadT, buf: *mut c_char, size: usize) -> i32 {
    if size < 16 {
        return ERANGE;
    }
    let mut tmp = [0u8; 17];
    if t == pthread_self() {
        let r = neg(unsafe { sys::sc(SYS_PRCTL, PR_GET_NAME, tmp.as_mut_ptr() as usize, 0, 0, 0, 0) });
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
        let fd = unsafe { sys::sc(SYS_OPENAT, AT_FDCWD as usize, p.as_ptr() as usize, O_RDONLY | O_CLOEXEC, 0, 0, 0) };
        if fd < 0 {
            return neg(fd);
        }
        let n = unsafe { sys::sc(SYS_READ, fd as usize, tmp.as_mut_ptr() as usize, 16, 0, 0, 0) };
        unsafe { sys::sc(SYS_CLOSE, fd as usize, 0, 0, 0, 0, 0) };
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
    while i < 16 && tmp[i] != 0 {
        unsafe { *buf.add(i) = tmp[i] as c_char };
        i += 1;
    }
    unsafe { *buf.add(i) = 0 };
    0
}

// ---- fork ----

/// `fork`: el de LLVM escribe el caché de tid de su `self` (`fork.cpp:33,47,58`), y en un hilo que
/// no creó LLVM desreferencia nulo. Acá: la lista de `pthread_atfork` de LLVM (por sus funciones,
/// sin tocar su estructura), la syscall, y en el hijo los cachés de tid de la isla en cero. En un
/// hilo de LLVM, además, se actualiza su `attrib->tid` en el hijo como hace LLVM, porque
/// `pthread_kill`/`pthread_getcpuclockid` de libmidland-c lo leen (offset verificado por
/// `llvm_layout`).
#[unsafe(no_mangle)]
pub extern "C" fn fork() -> i32 {
    unsafe { llvm_invoke_prepare() };
    const SYS_FORK: usize = 57;
    let r = unsafe { sys::sc(SYS_FORK, 0, 0, 0, 0, 0, 0) };
    if r == 0 {
        let t = crate::this_thread();
        t.tid = 0;
        t.rw_tid = 0;
        let s = if is_midland_thread() { core::ptr::null_mut() } else { llvm_handle_actual().attrib };
        if !s.is_null() {
            unsafe { (s as *mut u8).add(crate::sched::LLVM_TID_OFFSET).cast::<i32>().write_volatile(sys::gettid()) };
        }
        unsafe { llvm_invoke_child() };
        return 0;
    }
    if r < 0 {
        unsafe { *__llvm_libc_errno() = -r as i32 };
        return -1;
    }
    unsafe { llvm_invoke_parent() };
    r as i32
}
