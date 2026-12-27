//! `pthread_setschedparam` / `pthread_getschedparam` (reemplazan a `libc/src/kernel/pthread_sched.c`).
//! LLVM libc 22.1.8 no las tiene; Mesa las llama (`src/util/u_queue.c:350`: `SCHED_BATCH` para las
//! colas de baja prioridad), desde el hilo que crea la cola, sobre el hilo nuevo. En Linux la
//! política es por hilo: `sched_setscheduler`/`sched_getscheduler` con el tid. Devuelven el código
//! de error, sin tocar `errno` (POSIX).
//!
//! El tid de cada handle:
//! - el del hilo que llama: `gettid` directo al kernel;
//! - un hilo de C: lo sabe midlanx-core;
//! - uno de Rust de Midland: el que anotó su `pthread_self`;
//! - el principal: su tid es el pid del proceso.

use crate::hilos::{self, Handle, PthreadT};
use crate::nucleo::{RawInfo, midlanx_thread_info};
use crate::sys;
use core::ffi::c_void;
use midland_uapi::{consts, raw, types::sched_param};

const ESRCH: i32 = consts::ESRCH as i32;

pub(crate) fn tid_of(t: PthreadT) -> Result<i32, i32> {
    if t == hilos::pthread_self() {
        return Ok(sys::gettid());
    }
    let tid = match hilos::de_quien(t) {
        Handle::Nulo => 0,
        Handle::Principal => unsafe { raw::getpid() as i32 },
        // SAFETY: los dos apuntan a un hilo vivo (el que llama lo garantiza).
        Handle::Rust(p) => unsafe { (*p).tid },
        Handle::C(r) => unsafe {
            let mut i = core::mem::MaybeUninit::<RawInfo>::uninit();
            midlanx_thread_info(r, i.as_mut_ptr());
            i.assume_init().tid as i32
        },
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
