//! `pthread_spin_*`: los de LLVM toman el tid del dueño de su `self` (`pthread_spin_lock.cpp:34`,
//! `trylock.cpp:37`, `unlock.cpp:37` → `identifier.h:24-39`) y en un hilo que LLVM no creó
//! desreferencian nulo. Mismo `pthread_spinlock_t` de LLVM (`{unsigned char __lockword; pid_t
//! __owner}`), mismos errores: `EDEADLK` si el dueño vuelve a tomarlo, `EPERM` si otro lo suelta,
//! `EBUSY` en trylock y en destroy de uno tomado.
use crate::sys;
use midland_uapi::consts;
use core::sync::atomic::{AtomicI32, AtomicU8, Ordering};

const EBUSY: i32 = consts::EBUSY as i32;
const EDEADLK: i32 = consts::EDEADLK as i32;
const EPERM: i32 = consts::EPERM as i32;
const EINVAL: i32 = consts::EINVAL as i32;

#[repr(C)]
pub struct Spin {
    lock: AtomicU8,
    owner: AtomicI32,
}
const _: () = assert!(core::mem::size_of::<Spin>() == 8);

fn me() -> i32 {
    let t = crate::this_thread();
    if t.rw_tid == 0 {
        t.rw_tid = sys::gettid();
    }
    t.rw_tid
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_spin_init(s: *mut Spin, pshared: i32) -> i32 {
    if !(0..=1).contains(&pshared) {
        return EINVAL;
    }
    unsafe { s.write(Spin { lock: AtomicU8::new(0), owner: AtomicI32::new(0) }) };
    0
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_spin_destroy(s: *mut Spin) -> i32 {
    if unsafe { &*s }.lock.load(Ordering::Acquire) != 0 { EBUSY } else { 0 }
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_spin_lock(s: *mut Spin) -> i32 {
    let s = unsafe { &*s };
    let yo = me();
    if s.owner.load(Ordering::Relaxed) == yo {
        return EDEADLK;
    }
    while s.lock.swap(1, Ordering::Acquire) != 0 {
        while s.lock.load(Ordering::Relaxed) != 0 {
            core::hint::spin_loop();
        }
    }
    s.owner.store(yo, Ordering::Relaxed);
    0
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_spin_trylock(s: *mut Spin) -> i32 {
    let s = unsafe { &*s };
    if s.lock.swap(1, Ordering::Acquire) != 0 {
        return EBUSY;
    }
    s.owner.store(me(), Ordering::Relaxed);
    0
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_spin_unlock(s: *mut Spin) -> i32 {
    let s = unsafe { &*s };
    if s.lock.load(Ordering::Relaxed) == 0 || s.owner.load(Ordering::Relaxed) != me() {
        return EPERM;
    }
    s.owner.store(0, Ordering::Relaxed);
    s.lock.store(0, Ordering::Release);
    0
}
