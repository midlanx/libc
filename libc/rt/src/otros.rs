//! `pthread_kill`, `pthread_getcpuclockid` y `pthread_getattr_np`, que LLVM libc 22.1.8 no tiene. Las piden libdispatch
//! (despertar a sus workers), Mesa (`util_queue_get_thread_time_nano`) y el runtime de Swift (los límites de la pila).

use crate::abi::{self, NSIG, PthreadAttr};
use crate::hilos::{self, Handle, PthreadT};
use crate::nucleo::{RawInfo, midlanx_thread_info};
use crate::sched::tid_of;
use crate::sys;
use core::mem::MaybeUninit;
use midland_uapi::{consts, raw, types::__kernel_timespec};

const ESRCH: i32 = consts::ESRCH as i32;
const EINVAL: i32 = consts::EINVAL as i32;

unsafe extern "C" {
    /// src/kernel/pthread_stack.c: la pila del hilo que llama, por su mapeo en /proc/self/maps.
    fn __midland_stack_por_mapeo(attr: *mut PthreadAttr) -> i32;
}

/// La señal 0 sólo pregunta si el hilo existe.
#[unsafe(no_mangle)]
pub extern "C" fn pthread_kill(t: PthreadT, sig: i32) -> i32 {
    if !(0..=NSIG).contains(&sig) {
        return EINVAL;
    }
    match tid_of(t) {
        Ok(tid) => sys::errno_de(unsafe { raw::tgkill(raw::getpid() as i32, tid, sig) }),
        Err(e) => e,
    }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_getcpuclockid(t: PthreadT, clockid: *mut i32) -> i32 {
    let tid = match tid_of(t) {
        Ok(x) => x,
        Err(e) => return e,
    };
    let cid = abi::thread_cpuclock_sched(tid);
    let mut res = __kernel_timespec { tv_sec: 0, tv_nsec: 0 };
    let r = unsafe { raw::clock_getres(cid, &mut res) };
    if r < 0 {
        return if r == -(EINVAL as isize) { ESRCH } else { -r as i32 };
    }
    unsafe { *clockid = cid };
    0
}

/// La pila de un hilo de C la sabe midlanx-core, desde cualquier hilo. La del principal y la de uno de Rust salen de su
/// mapeo, que sólo se puede medir desde adentro: la de otro da `ESRCH`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_getattr_np(t: PthreadT, attr: *mut PthreadAttr) -> i32 {
    match hilos::de_quien(t) {
        Handle::C(r) => {
            let mut i = MaybeUninit::<RawInfo>::uninit();
            // SAFETY: un handle de un hilo vivo (POSIX).
            let i = unsafe {
                midlanx_thread_info(r, i.as_mut_ptr());
                i.assume_init()
            };
            unsafe {
                *attr = PthreadAttr {
                    detachstate: i.attr.detached,
                    stack: i.attr.stack,
                    stacksize: i.attr.stack_size,
                    guardsize: i.attr.guard_size,
                }
            };
            0
        }
        Handle::Nulo => ESRCH,
        _ if t != hilos::pthread_self() => ESRCH,
        _ => unsafe { __midland_stack_por_mapeo(attr) },
    }
}
