//! `pthread_rwlock_*` sobre futex, en el `pthread_rwlock_t` de LLVM libc 22.1.8 (32 bytes, ver
//! `llvm-libc-types/pthread_rwlock_t.h`). El de LLVM toma el tid del dueño de su `self`
//! (`rwlock.h:361,396,522` → `identifier.h:24-39`): en un hilo que LLVM no creó desreferencia nulo.
//!
//! Layout (los nombres de LLVM a la izquierda; `PTHREAD_RWLOCK_INITIALIZER` es todo cero, y todo
//! cero es "libre, privado"):
//!
//! | offset | LLVM | acá |
//! |---|---|---|
//! | 0 | `__is_pshared:1, __preference:1` | igual (bit 0, bit 1) |
//! | 4 | `__state` | 0 libre, n > 0 lectores, -1 escritor |
//! | 8 | `__writer_tid` | tid del escritor (para `EDEADLK` y `EPERM`) |
//! | 12 | `__wait_queue_mutex` | cuántos duermen |
//! | 16 | `__pending_readers` | la palabra del futex: cambia en cada liberación con gente esperando |
//! | 20-31 | el resto | sin uso |
//!
//! Preferencia de lectores (la de LLVM por omisión). La de escritores no está implementada: si se
//! pide, `init` usa la de lectores, devuelve 0 y avisa por stderr (una vez por proceso). Antes daba
//! `ENOTSUP` sin escribir el lock, y un llamador que no mira el retorno quedaba con un lock basura;
//! `ENOTSUP` tampoco está entre los errores de POSIX para `pthread_rwlock_init` (auditoría del paso
//! 2+3 v2; test `hilos`, caso 20). Las esperas: `FUTEX_WAIT_BITSET` con plazo
//! absoluto en el reloj pedido. Ordenamiento: quien va a dormir anota `waiters` *antes* de leer la
//! palabra y volver a mirar el estado; quien libera publica el estado y *después* mira `waiters`
//! (todo `SeqCst`): o el que duerme ve el lock libre, o el que libera lo ve y lo despierta.

use crate::sys;
use midland_uapi::{consts, raw, types::__kernel_timespec};
use core::sync::atomic::{AtomicI32, AtomicU32, Ordering::SeqCst, Ordering::Relaxed};

const EBUSY: i32 = consts::EBUSY as i32;
const EDEADLK: i32 = consts::EDEADLK as i32;
const EPERM: i32 = consts::EPERM as i32;
const EINVAL: i32 = consts::EINVAL as i32;
const EAGAIN: i32 = consts::EAGAIN as i32;
const ETIMEDOUT: i32 = consts::ETIMEDOUT as i32;

const FUTEX_WAIT_BITSET: i32 = consts::FUTEX_WAIT_BITSET as i32;
const FUTEX_WAKE: i32 = consts::FUTEX_WAKE as i32;
const FUTEX_PRIVATE_FLAG: i32 = consts::FUTEX_PRIVATE_FLAG as i32;
const FUTEX_CLOCK_REALTIME: i32 = consts::FUTEX_CLOCK_REALTIME as i32;
const FUTEX_BITSET_MATCH_ANY: u32 = consts::FUTEX_BITSET_MATCH_ANY;

const CLOCK_REALTIME: i32 = consts::CLOCK_REALTIME as i32;
const CLOCK_MONOTONIC: i32 = consts::CLOCK_MONOTONIC as i32;

#[repr(C)]
pub struct RwLock {
    flags: AtomicU32,
    state: AtomicI32,
    writer: AtomicI32,
    waiters: AtomicU32,
    seq: AtomicU32,
    _resto: [u32; 3],
}
const _: () = assert!(core::mem::size_of::<RwLock>() == 32);

#[repr(C)]
pub struct RwLockAttr {
    pshared: i32,
    pref: i32,
}

#[repr(C)]
pub struct Timespec {
    tv_sec: i64,
    tv_nsec: i64,
}

/// El tid de este hilo, en caché por hilo: el dueño de un rwlock sólo se compara contra el hilo que
/// lo pide. `fork` (hilos.rs) lo pone en cero en el hijo, que así lo vuelve a pedir al kernel.
fn me() -> i32 {
    let t = crate::this_thread();
    if t.rw_tid == 0 {
        t.rw_tid = sys::gettid();
    }
    t.rw_tid
}

impl RwLock {
    fn private(&self) -> i32 {
        if self.flags.load(Relaxed) & 1 == 0 { FUTEX_PRIVATE_FLAG } else { 0 }
    }

    /// Duerme mientras `seq` valga `g`. `Err(ETIMEDOUT)` si venció el plazo.
    fn wait(&self, g: u32, plazo: Option<(i32, *const Timespec)>) -> Result<(), i32> {
        let (op, ts) = match plazo {
            None => (FUTEX_WAIT_BITSET | self.private(), core::ptr::null()),
            Some((clock, ts)) => {
                let rt = if clock == CLOCK_REALTIME { FUTEX_CLOCK_REALTIME } else { 0 };
                (FUTEX_WAIT_BITSET | self.private() | rt, ts.cast::<__kernel_timespec>())
            }
        };
        let r = unsafe { raw::futex(self.seq.as_ptr(), op, g, ts, core::ptr::null_mut(), FUTEX_BITSET_MATCH_ANY) };
        if r == -(consts::ETIMEDOUT as isize) {
            return Err(ETIMEDOUT);
        }
        Ok(()) // 0, EAGAIN (cambió la palabra) o EINTR: volver a mirar
    }

    fn wake_all(&self) {
        if self.waiters.load(SeqCst) > 0 {
            self.seq.fetch_add(1, SeqCst);
            unsafe { raw::futex(self.seq.as_ptr(), FUTEX_WAKE | self.private(), i32::MAX as u32, core::ptr::null(), core::ptr::null_mut(), 0) };
        }
    }

    fn rdlock(&self, intento: bool, plazo: Option<(i32, *const Timespec)>) -> i32 {
        loop {
            let s = self.state.load(Relaxed);
            if s >= 0 {
                if s == i32::MAX {
                    return EAGAIN;
                }
                if self.state.compare_exchange_weak(s, s + 1, SeqCst, Relaxed).is_ok() {
                    return 0;
                }
                continue;
            }
            if self.writer.load(Relaxed) == me() {
                return EDEADLK;
            }
            if intento {
                return EBUSY;
            }
            self.waiters.fetch_add(1, SeqCst);
            let g = self.seq.load(SeqCst);
            let r = if self.state.load(SeqCst) >= 0 { Ok(()) } else { self.wait(g, plazo) };
            self.waiters.fetch_sub(1, SeqCst);
            if let Err(e) = r {
                return e;
            }
        }
    }

    fn wrlock(&self, intento: bool, plazo: Option<(i32, *const Timespec)>) -> i32 {
        let yo = me();
        loop {
            if self.state.compare_exchange_weak(0, -1, SeqCst, Relaxed).is_ok() {
                self.writer.store(yo, Relaxed);
                return 0;
            }
            if self.state.load(Relaxed) == -1 && self.writer.load(Relaxed) == yo {
                return EDEADLK;
            }
            if intento {
                return EBUSY;
            }
            self.waiters.fetch_add(1, SeqCst);
            let g = self.seq.load(SeqCst);
            let r = if self.state.load(SeqCst) == 0 { Ok(()) } else { self.wait(g, plazo) };
            self.waiters.fetch_sub(1, SeqCst);
            if let Err(e) = r {
                return e;
            }
        }
    }

    fn unlock(&self) -> i32 {
        let s = self.state.load(Relaxed);
        if s == -1 {
            if self.writer.load(Relaxed) != me() {
                return EPERM;
            }
            self.writer.store(0, Relaxed);
            self.state.store(0, SeqCst);
        } else if s > 0 {
            self.state.fetch_sub(1, SeqCst);
        } else {
            return EPERM;
        }
        self.wake_all();
        0
    }
}

fn plazo_valido(clock: i32, ts: *const Timespec) -> Result<Option<(i32, *const Timespec)>, i32> {
    if clock != CLOCK_REALTIME && clock != CLOCK_MONOTONIC {
        return Err(EINVAL);
    }
    if ts.is_null() {
        return Err(EINVAL);
    }
    let n = unsafe { (*ts).tv_nsec };
    if !(0..1_000_000_000).contains(&n) {
        return Err(EINVAL);
    }
    Ok(Some((clock, ts)))
}

static AVISO_PREF: core::sync::atomic::AtomicBool = core::sync::atomic::AtomicBool::new(false);

#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_rwlock_init(rw: *mut RwLock, attr: *const RwLockAttr) -> i32 {
    let (pshared, pref) = if attr.is_null() { (0, 0) } else { unsafe { ((*attr).pshared, (*attr).pref) } };
    if !(0..=1).contains(&pshared) || !(0..=2).contains(&pref) {
        return EINVAL;
    }
    // Preferencia de escritores (PTHREAD_RWLOCK_PREFER_WRITER_NP = 1, _NONRECURSIVE_NP = 2): no está
    // implementada. Se usa la de lectores y se dice (una vez: una biblioteca puede crear muchos).
    if pref != 0 && !AVISO_PREF.swap(true, SeqCst) {
        sys::warn("libc-rt: pthread_rwlock_init: la preferencia de escritores no está implementada; \
                   se usa la de lectores (se avisa una vez)\n");
    }
    unsafe {
        rw.write(RwLock {
            flags: AtomicU32::new(pshared as u32 & 1),
            state: AtomicI32::new(0),
            writer: AtomicI32::new(0),
            waiters: AtomicU32::new(0),
            seq: AtomicU32::new(0),
            _resto: [0; 3],
        })
    };
    0
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_rwlock_destroy(rw: *mut RwLock) -> i32 {
    if unsafe { &*rw }.state.load(SeqCst) != 0 { EBUSY } else { 0 }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_rwlock_rdlock(rw: *mut RwLock) -> i32 {
    unsafe { &*rw }.rdlock(false, None)
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_rwlock_tryrdlock(rw: *mut RwLock) -> i32 {
    unsafe { &*rw }.rdlock(true, None)
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_rwlock_timedrdlock(rw: *mut RwLock, abs: *const Timespec) -> i32 {
    unsafe { pthread_rwlock_clockrdlock(rw, CLOCK_REALTIME, abs) }
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_rwlock_clockrdlock(rw: *mut RwLock, clock: i32, abs: *const Timespec) -> i32 {
    let l = unsafe { &*rw };
    // POSIX: si el lock se puede tomar sin esperar, el plazo no se valida.
    let r = l.rdlock(true, None);
    if r == 0 || r == EDEADLK || r == EAGAIN {
        return r;
    }
    match plazo_valido(clock, abs) {
        Ok(p) => l.rdlock(false, p),
        Err(e) => e,
    }
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_rwlock_wrlock(rw: *mut RwLock) -> i32 {
    unsafe { &*rw }.wrlock(false, None)
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_rwlock_trywrlock(rw: *mut RwLock) -> i32 {
    unsafe { &*rw }.wrlock(true, None)
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_rwlock_timedwrlock(rw: *mut RwLock, abs: *const Timespec) -> i32 {
    unsafe { pthread_rwlock_clockwrlock(rw, CLOCK_REALTIME, abs) }
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_rwlock_clockwrlock(rw: *mut RwLock, clock: i32, abs: *const Timespec) -> i32 {
    let l = unsafe { &*rw };
    let r = l.wrlock(true, None);
    if r == 0 || r == EDEADLK {
        return r;
    }
    match plazo_valido(clock, abs) {
        Ok(p) => l.wrlock(false, p),
        Err(e) => e,
    }
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pthread_rwlock_unlock(rw: *mut RwLock) -> i32 {
    unsafe { &*rw }.unlock()
}

