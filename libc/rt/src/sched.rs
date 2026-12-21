//! `pthread_setschedparam` / `pthread_getschedparam` (reemplazan a `libc/src/kernel/pthread_sched.c`).
//! LLVM libc 22.1.8 no las tiene; Mesa las llama (`src/util/u_queue.c:350`: `SCHED_BATCH` para las
//! colas de baja prioridad), desde el hilo que crea la cola, sobre el hilo nuevo. En Linux la
//! política es por hilo: `sched_setscheduler`/`sched_getscheduler` con el tid. Devuelven el código
//! de error, sin tocar `errno` (POSIX).
//!
//! El tid de cada handle:
//! - el del hilo que llama: `gettid` directo al kernel;
//! - un handle propio (hilo que LLVM no creó, [`crate::hilos`]): el tid que anotó su `pthread_self`;
//! - el handle de **otro** hilo de LLVM: el tid está sólo en su `ThreadAttributes` (lo escribe el
//!   kernel con `CLONE_PARENT_SETTID`, `linux/thread.cpp:303`). LLVM no lo expone por ninguna función
//!   pública (su `pthread_equal` y `pthread_getname_np` lo leen por dentro). Se lee en
//!   `LLVM_TID_OFFSET`, y el test `llvm_layout` (libc/tests) lo compara con `offsetof` contra el
//!   header de LLVM fijado: si una versión nueva lo mueve, la suite falla.
//!
//! Ya no usa `pthread_equal` de LLVM (`Thread::operator==` desreferenciaba el `self` nulo del hilo
//! que llama: `linux/thread.cpp:383-385`, medido en `vk_render` desde un hilo crudo).

use crate::hilos::{self, PthreadT};
use crate::sys;
use core::ffi::c_void;
use midland_uapi::{consts, raw, types::sched_param};

const ESRCH: i32 = consts::ESRCH as i32;

/// `offsetof(ThreadAttributes, tid)` en LLVM libc 22.1.8, x86_64 (verificado por `llvm_layout`).
pub const LLVM_TID_OFFSET: usize = 0x34;

pub(crate) fn tid_of(t: PthreadT) -> Result<i32, i32> {
    if t.attrib.is_null() {
        return Err(ESRCH);
    }
    if t == hilos::pthread_self() {
        return Ok(sys::gettid());
    }
    let tid = match hilos::own(t) {
        // SAFETY: un handle propio apunta al PerThread de un hilo vivo (el que llama lo garantiza).
        Some(p) => unsafe { (*p).tid },
        // SAFETY: un handle de LLVM apunta a su ThreadAttributes (ver LLVM_TID_OFFSET).
        None => unsafe { (t.attrib as *const u8).add(LLVM_TID_OFFSET).cast::<i32>().read_volatile() },
    };
    if tid > 0 { Ok(tid) } else { Err(ESRCH) }
}

use crate::sys::errno_de as err;

#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_setschedparam(t: PthreadT, policy: i32, param: *const c_void) -> i32 {
    match tid_of(t) {
        Err(e) => e,
        Ok(tid) => err(unsafe { raw::sched_setscheduler(tid, policy, param as *mut sched_param) }),
    }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_getschedparam(t: PthreadT, policy: *mut i32, param: *mut c_void) -> i32 {
    let tid = match tid_of(t) {
        Err(e) => return e,
        Ok(tid) => tid,
    };
    let p = unsafe { raw::sched_getscheduler(tid) };
    if err(p) != 0 {
        return err(p);
    }
    let e = err(unsafe { raw::sched_getparam(tid, param as *mut sched_param) });
    if e != 0 {
        return e;
    }
    unsafe { *policy = p as i32 };
    0
}
