//! La caché de transferencia, como la de TCMalloc (`transfer_cache.h`): entre las cachés por índice
//! (`cache`) y las centrales (`arena`), una pila de bloques por (zona, clase) que se mueven de a lotes.
//!
//! Para qué (doc 31): cuando la caché de un índice se llena, la mitad pasa acá de una vez, y cuando la de
//! otro índice se vacía, saca un lote de acá. Así un bloque que alocó un hilo y libera otro (el free
//! remoto) va de una caché a la otra copiando punteros, sin tocar el bitmap `ocupado` de su span ni
//! recorrerlo. Las centrales quedan para lo que no entra acá (y para sacar bloques nuevos de un span).
//!
//! Un bloque en esta pila sigue `ocupado` en su span (está fuera de él, como en una caché) y no `vivo`.
use super::arena::{self, Lock, ZONAS};
use super::clases::NCLASES;
use core::cell::UnsafeCell;
use core::sync::atomic::{AtomicU32, Ordering};

/// Cuántos bloques se mueven de una vez entre una caché y esta pila: la mitad de una caché.
pub const LOTE: usize = super::cache::CAP / 2;
/// Cuántos bloques guarda cada pila (zona, clase): 16 lotes.
pub const TCAP: usize = 16 * LOTE;

struct Pila {
    lock: Lock,
    /// Cuántos hay (también se lee sin el lock, para las estadísticas).
    n: AtomicU32,
    v: UnsafeCell<[usize; TCAP]>,
}
// SAFETY: `v` sólo se toca con `lock` tomado.
unsafe impl Sync for Pila {}

static PILAS: [[Pila; NCLASES]; ZONAS] =
    [const { [const { Pila { lock: Lock::new(), n: AtomicU32::new(0), v: UnsafeCell::new([0; TCAP]) } }; NCLASES] }; ZONAS];

/// Mete los bloques de `ps` que entren; devuelve cuántos entraron (los primeros).
pub fn meter(zona: usize, clase: usize, ps: &[usize]) -> usize {
    let p = &PILAS[zona][clase];
    p.lock.lock();
    let n = p.n.load(Ordering::Relaxed) as usize;
    let k = ps.len().min(TCAP - n);
    // SAFETY: con el lock.
    let v = unsafe { &mut *p.v.get() };
    v[n..n + k].copy_from_slice(&ps[..k]);
    p.n.store((n + k) as u32, Ordering::Relaxed);
    p.lock.unlock();
    k
}

/// Saca hasta `out.len()` bloques (los últimos que entraron: los más calientes). Devuelve cuántos.
pub fn sacar(zona: usize, clase: usize, out: &mut [usize]) -> usize {
    let p = &PILAS[zona][clase];
    if p.n.load(Ordering::Relaxed) == 0 {
        return 0;
    }
    p.lock.lock();
    let n = p.n.load(Ordering::Relaxed) as usize;
    let k = out.len().min(n);
    // SAFETY: con el lock.
    let v = unsafe { &*p.v.get() };
    out[..k].copy_from_slice(&v[n - k..n]);
    p.n.store((n - k) as u32, Ordering::Relaxed);
    p.lock.unlock();
    k
}

/// Pasa todo a las centrales (para `vaciar`: después, `recortar` ve los spans vacíos). Devuelve cuántos.
pub fn vaciar() -> usize {
    let mut movidos = 0;
    let mut lote = [0usize; LOTE];
    for z in 0..ZONAS {
        for cl in 0..NCLASES {
            loop {
                let k = sacar(z, cl, &mut lote);
                if k == 0 {
                    break;
                }
                arena::meter(z, cl, &lote[..k]);
                movidos += k;
            }
        }
    }
    movidos
}

/// Cuántos bloques hay en las pilas.
pub fn en_pilas() -> usize {
    PILAS.iter().flatten().map(|p| p.n.load(Ordering::Relaxed) as usize).sum()
}
