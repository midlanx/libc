//! Las funciones de libmidland-c (C) que reciben un `pthread_t` y leían `ThreadAttributes` de LLVM:
//! `pthread_kill`, `pthread_getcpuclockid` y `pthread_getattr_np`. La pública está acá; con un
//! handle de un hilo de Midland actúa sobre la isla, y sólo con un handle de LLVM llama a la de C
//! (`__midland_llvm_*`, src/kernel/pthread_{kill,clock,stack}.c). Nunca le pasa a LLVM un handle de
//! Midland (contrato del gancho v2.1 §4).

use crate::hilos::{self, PthreadT};
use crate::sys;
use core::ffi::c_void;
use midland_uapi::{consts, raw, types::__kernel_timespec};

const ESRCH: i32 = consts::ESRCH as i32;
const EINVAL: i32 = consts::EINVAL as i32;
// _NSIG de x86_64 (las señales de tiempo real incluidas): no es UAPI de x86 (está en asm-generic/signal.h, que
// asm/signal.h no incluye) y el NSIG de los headers instalados vale 32, el número viejo. Lo define la libc.
const NSIG: i32 = 64;

unsafe extern "C" {
    fn __midland_llvm_pthread_kill(t: PthreadT, sig: i32) -> i32;
    fn __midland_llvm_pthread_getcpuclockid(t: PthreadT, clockid: *mut i32) -> i32;
    fn __midland_llvm_pthread_getattr_np(t: PthreadT, attr: *mut c_void) -> i32;
    fn __midland_stack_por_mapeo(attr: *mut c_void) -> i32;
}

/// El tid de un hilo de Midland vivo, por su handle de la isla.
fn tid_midland(t: PthreadT) -> Result<i32, i32> {
    if t == hilos::pthread_self() {
        return Ok(sys::gettid());
    }
    match hilos::own(t) {
        // SAFETY: un handle de la isla apunta al PerThread de un hilo vivo.
        Some(p) => match unsafe { (*p).tid } {
            x if x > 0 => Ok(x),
            _ => Err(ESRCH),
        },
        None => Err(ESRCH),
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn pthread_kill(t: PthreadT, sig: i32) -> i32 {
    if hilos::own(t).is_none() {
        return unsafe { __midland_llvm_pthread_kill(t, sig) };
    }
    if !(0..=NSIG).contains(&sig) {
        return EINVAL;
    }
    let tid = match tid_midland(t) {
        Ok(x) => x,
        Err(e) => return e,
    };
    let pid = unsafe { raw::getpid() } as i32;
    sys::errno_de(unsafe { raw::tgkill(pid, tid, sig) })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_getcpuclockid(t: PthreadT, clockid: *mut i32) -> i32 {
    if hilos::own(t).is_none() {
        return unsafe { __midland_llvm_pthread_getcpuclockid(t, clockid) };
    }
    let tid = match tid_midland(t) {
        Ok(x) => x,
        Err(e) => return e,
    };
    // MAKE_THREAD_CPUCLOCK(tid, CPUCLOCK_SCHED) = (~tid << 3) | 6 (include/linux/posix-timers.h).
    let cid = ((!(tid as u32)) << 3 | 6) as i32;
    let mut res = __kernel_timespec { tv_sec: 0, tv_nsec: 0 };
    let r = unsafe { raw::clock_getres(cid, &mut res) };
    if r < 0 {
        return if r == -(EINVAL as isize) { ESRCH } else { -r as i32 };
    }
    unsafe { *clockid = cid };
    0
}

/// Con un handle de Midland: el del hilo que llama sale del mapeo de su pila; el de otro hilo de
/// Midland, `ESRCH` (la isla no sabe dónde está su pila: la armó midland-kernel).
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_getattr_np(t: PthreadT, attr: *mut c_void) -> i32 {
    if hilos::own(t).is_none() {
        return unsafe { __midland_llvm_pthread_getattr_np(t, attr) };
    }
    if t != hilos::pthread_self() {
        return ESRCH;
    }
    unsafe { __midland_stack_por_mapeo(attr) }
}
