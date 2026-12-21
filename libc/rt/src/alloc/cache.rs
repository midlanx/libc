//! La caché del camino rápido, como la de TCMalloc: una pila de bloques libres por (índice, zona, clase),
//! manejada con secciones críticas de rseq. El índice es el `mm_cid` de rseq (el id de concurrencia del
//! proceso: va de 0 a la cantidad de hilos que corren a la vez) o, con la feature `alloc-por-cpu`, el
//! `cpu_id` (va de 0 a la cantidad de CPUs).
//!
//! Una sección crítica de rseq: el kernel, si interrumpe al hilo (o lo migra) entre `inicio` y `commit`,
//! lo manda al manejador de abort, que reintenta. Así el pop y el push sobre la pila del índice actual son
//! atómicos sin locks: el índice se lee ADENTRO de la sección, y el commit es una sola escritura (el largo).
//!
//! Vaciar las cachés de otros hilos (TCMalloc hace lo mismo): se prende `stop` en cada pila (las
//! secciones críticas lo leen y se van al camino lento), y `membarrier(PRIVATE_EXPEDITED_RSEQ)` reinicia
//! las secciones que estaban en vuelo con el valor viejo. Después de eso, las pilas son del que vacía.
use super::arena::{self, ZONAS};
use super::clases::NCLASES;
use core::arch::asm;
use core::sync::atomic::{AtomicU32, AtomicU64, AtomicUsize, Ordering};
use midland_uapi::consts::*;
use midland_uapi::raw;
use midland_uapi::types::rseq;

pub const IDX_MAX: usize = 64;
pub const CAP: usize = 64;
const SLOT: usize = 8 + CAP * 8;
/// Los bytes de un índice, redondeados a potencia de dos (doc 31): la dirección de la fila del índice sale
/// de un corrimiento y no de multiplicar (el `imul` estaba en la cadena índice → slot → largo de cada
/// operación). Lo de más es espacio de direcciones: las páginas que no se tocan no ocupan memoria.
const FILA: usize = (ZONAS * NCLASES * SLOT).next_power_of_two();
const FILA_SHIFT: u32 = FILA.trailing_zeros();
pub const BYTES: usize = IDX_MAX * FILA;
const RSEQ_SIG: u32 = 0x5305_3053;

#[cfg(not(feature = "alloc-por-cpu"))]
const OFF_IDX: usize = core::mem::offset_of!(rseq, mm_cid);
#[cfg(feature = "alloc-por-cpu")]
const OFF_IDX: usize = core::mem::offset_of!(rseq, cpu_id);
pub const INDICE: &str = if cfg!(feature = "alloc-por-cpu") { "cpu_id" } else { "mm_cid" };

static CACHE: AtomicUsize = AtomicUsize::new(0);
pub static R_MEMBARRIER: AtomicU64 = AtomicU64::new(u64::MAX);
pub static SIN_RSEQ: AtomicU32 = AtomicU32::new(0);
pub static IDX_VISTO_MAX: AtomicU32 = AtomicU32::new(0);

#[repr(C, align(64))]
struct Area(rseq);

/// El área de rseq del hilo. `cpu_id` y `mm_cid` empiezan en u32::MAX (RSEQ_CPU_ID_UNINITIALIZED): un
/// hilo que todavía no registró rseq, o que no pudo, lee un índice ≥ IDX_MAX y el camino rápido se va al
/// lento (que registra). Así el camino rápido no pregunta si el hilo está registrado (doc 31).
#[thread_local]
static mut AREA: Area = Area(rseq {
    cpu_id_start: 0,
    cpu_id: u32::MAX,
    rseq_cs: 0,
    flags: 0,
    node_id: 0,
    mm_cid: u32::MAX,
    slice_ctrl: unsafe { core::mem::zeroed() },
    __reserved: 0,
    end: [],
});
/// 0: sin intentar; 1: registrado; 2: no se pudo (el hilo ya tenía rseq, o el kernel no lo da).
#[thread_local]
static mut REG: u8 = 0;

pub fn iniciar() -> bool {
    let c = arena::mapear(BYTES + 4096, false);
    if c == 0 {
        return false;
    }
    unsafe {
        raw::madvise((c + BYTES) as u64, 4096, MADV_GUARD_INSTALL as i32);
        raw::mseal(c as u64, (BYTES + 4096) as u64, 0);
    }
    CACHE.store(c, Ordering::Release);
    let r = unsafe { raw::membarrier(MEMBARRIER_CMD_REGISTER_PRIVATE_EXPEDITED_RSEQ as i32, 0, 0) };
    R_MEMBARRIER.store(r as u64, Ordering::Relaxed);
    true
}

/// Registra rseq en este hilo si todavía no se intentó (camino lento). true si quedó registrado.
#[cold]
pub fn registrar() -> bool {
    unsafe {
        let a = &raw mut AREA.0;
        match REG {
            1 => true,
            2 => false,
            _ => {
                let r = raw::rseq(a, core::mem::size_of::<rseq>() as u32, 0, RSEQ_SIG);
                if r == 0 {
                    REG = 1;
                    true
                } else {
                    REG = 2;
                    SIN_RSEQ.fetch_add(1, Ordering::Relaxed);
                    false
                }
            }
        }
    }
}

#[inline(always)]
fn area() -> *mut rseq {
    unsafe { &raw mut AREA.0 }
}

/// El slot (zona, clase) del índice 0; los demás índices están a FILA bytes.
#[inline(always)]
fn base(zona: usize, clase: usize) -> usize {
    CACHE.load(Ordering::Relaxed) + (zona * NCLASES + clase) * SLOT
}

/// Saca un bloque de la pila del índice actual. 0 si está vacía, parada, o el hilo no tiene rseq (el
/// índice vale u32::MAX hasta que el kernel lo escribe). Va inline en el camino rápido (doc 31).
#[inline(always)]
pub fn pop(zona: usize, clase: usize) -> usize {
    let rs = area();
    let b = base(zona, clase);
    let out: usize;
    unsafe {
        asm!(
            "7:",
            "lea {t}, [rip + 3f]",
            "mov qword ptr [{rs} + 8], {t}",
            "2:",
            "mov {i:e}, dword ptr [{rs} + {off}]",
            "cmp {i:e}, {imax}",
            "jae 5f",
            "shl {i}, {fs}",
            "add {i}, {b}",
            "cmp dword ptr [{i} + 4], 0",
            "jne 5f",
            "mov {n:e}, dword ptr [{i}]",
            "test {n:e}, {n:e}",
            "jz 5f",
            "dec {n:e}",
            "mov {o}, qword ptr [{i} + 8 + {n} * 8]",
            "mov dword ptr [{i}], {n:e}",
            "6:",
            "jmp 8f",
            ".pushsection __rseq_cs, \"aw\"",
            ".balign 32",
            "3:",
            ".long 0, 0",
            ".quad 2b, 6b - 2b, 4f",
            ".popsection",
            ".byte 0x0f, 0xb9, 0x3d",
            ".long 0x53053053",
            "4:",
            "jmp 7b",
            "5:",
            "xor {o:e}, {o:e}",
            "8:",
            rs = in(reg) rs,
            b = in(reg) b,
            o = out(reg) out,
            i = out(reg) _,
            n = out(reg) _,
            t = out(reg) _,
            off = const OFF_IDX,
            imax = const IDX_MAX,
            fs = const FILA_SHIFT,
        );
    }
    out
}

/// Mete un bloque en la pila del índice actual. false si está llena, parada o sin rseq.
#[inline(always)]
pub fn push(zona: usize, clase: usize, p: usize) -> bool {
    let rs = area();
    let b = base(zona, clase);
    let ok: u32;
    unsafe {
        asm!(
            "7:",
            "lea {t}, [rip + 3f]",
            "mov qword ptr [{rs} + 8], {t}",
            "2:",
            "mov {i:e}, dword ptr [{rs} + {off}]",
            "cmp {i:e}, {imax}",
            "jae 5f",
            "shl {i}, {fs}",
            "add {i}, {b}",
            "cmp dword ptr [{i} + 4], 0",
            "jne 5f",
            "mov {n:e}, dword ptr [{i}]",
            "cmp {n:e}, {cap}",
            "jae 5f",
            "mov qword ptr [{i} + 8 + {n} * 8], {p}",
            "inc {n:e}",
            "mov dword ptr [{i}], {n:e}",
            "6:",
            "mov {ok:e}, 1",
            "jmp 8f",
            ".pushsection __rseq_cs, \"aw\"",
            ".balign 32",
            "3:",
            ".long 0, 0",
            ".quad 2b, 6b - 2b, 4f",
            ".popsection",
            ".byte 0x0f, 0xb9, 0x3d",
            ".long 0x53053053",
            "4:",
            "jmp 7b",
            "5:",
            "xor {ok:e}, {ok:e}",
            "8:",
            rs = in(reg) rs,
            b = in(reg) b,
            p = in(reg) p,
            ok = out(reg) ok,
            i = out(reg) _,
            n = out(reg) _,
            t = out(reg) _,
            off = const OFF_IDX,
            imax = const IDX_MAX,
            fs = const FILA_SHIFT,
            cap = const CAP,
        );
    }
    ok != 0
}

/// El índice actual de este hilo (para las estadísticas), o u32::MAX sin rseq.
pub fn indice() -> u32 {
    if !registrar() {
        return u32::MAX;
    }
    unsafe { core::ptr::read_volatile((area() as *const u8).add(OFF_IDX) as *const u32) }
}

/// Vacía todas las cachés de todos los hilos a las centrales. Devuelve cuántos bloques movió, o
/// None si membarrier no está registrado (entonces no es seguro hacerlo con otros hilos corriendo).
pub fn vaciar() -> Option<usize> {
    if R_MEMBARRIER.load(Ordering::Relaxed) != 0 {
        return None;
    }
    let c = CACHE.load(Ordering::Relaxed);
    let stop = |i: usize, z: usize, cl: usize| unsafe { &*((c + i * FILA + (z * NCLASES + cl) * SLOT + 4) as *const AtomicU32) };
    for i in 0..IDX_MAX {
        for z in 0..ZONAS {
            for cl in 0..NCLASES {
                stop(i, z, cl).store(1, Ordering::SeqCst);
            }
        }
    }
    // Toda sección crítica que leyó stop = 0 se reinicia (y ahora lee 1) o ya hizo su commit.
    unsafe { raw::membarrier(MEMBARRIER_CMD_PRIVATE_EXPEDITED_RSEQ as i32, 0, 0) };
    let mut movidos = 0;
    let mut lote = [0usize; CAP];
    for i in 0..IDX_MAX {
        for z in 0..ZONAS {
            for cl in 0..NCLASES {
                let slot = c + i * FILA + (z * NCLASES + cl) * SLOT;
                let len = unsafe { &*(slot as *const AtomicU32) };
                let n = len.load(Ordering::SeqCst) as usize;
                for (k, l) in lote.iter_mut().enumerate().take(n) {
                    *l = unsafe { *((slot + 8 + k * 8) as *const usize) };
                }
                len.store(0, Ordering::SeqCst);
                if n > 0 {
                    arena::meter(z, cl, &lote[..n]);
                    movidos += n;
                }
                stop(i, z, cl).store(0, Ordering::SeqCst);
            }
        }
    }
    Some(movidos)
}

/// Cuántos bloques hay en las cachés, y cuántos índices tienen alguno (la memoria que retienen).
pub fn en_caches() -> (usize, usize) {
    let c = CACHE.load(Ordering::Relaxed);
    let (mut bloques, mut indices) = (0, 0);
    for i in 0..IDX_MAX {
        let mut algo = false;
        for k in 0..ZONAS * NCLASES {
            let n = unsafe { &*((c + i * FILA + k * SLOT) as *const AtomicU32) }.load(Ordering::Relaxed) as usize;
            bloques += n;
            algo |= n > 0;
        }
        indices += algo as usize;
    }
    (bloques, indices)
}

pub fn nota_indice() {
    let i = indice();
    if i != u32::MAX {
        IDX_VISTO_MAX.fetch_max(i, Ordering::Relaxed);
    }
}
