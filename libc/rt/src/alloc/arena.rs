//! La arena: 64 GiB de espacio de direcciones (MAP_NORESERVE, MADV_HUGEPAGE) partidos en spans de
//! 64 KiB, y los datos del allocator APARTE de los bloques que entrega (como mimalloc y PartitionAlloc):
//! una tabla por span, en otro mmap, con una página de guarda al final (MADV_GUARD_INSTALL) y sellada
//! con mseal (no se puede desmapear ni cambiar su protección). Un C que escribe de más en un bloque pisa
//! otro bloque, nunca los datos del allocator.
//!
//! La tabla va en columnas (doc 31), cada una indexada por span con un desplazamiento, sin multiplicar:
//! - `cab`: 4 bytes por span con el estado, la zona y la clase juntos. El free los compara con UNA
//!   carga; y como son 16 spans por línea de caché, con muchos spans la columna entra en L1 (medido:
//!   con el `Meta` de 1040 bytes de antes, la cabecera de un span al azar fallaba L1 en cada free).
//! - `vivo` y `ocupado`: un bitmap por span cada una (512 bytes, alineados a línea):
//!   - `vivo`: el bloque está en manos del usuario (lo prende malloc, lo apaga free: un free con el bit
//!     apagado es un free doble);
//!   - `ocupado`: el bloque salió del span (al usuario o a una caché).
//! - `resto`: lo que sólo usan los caminos lentos (listas, cuántos bloques afuera, largo de corrida,
//!   desde cuándo está vacío).
//!
//! Las centrales (una por zona y clase) reparten bloques a las cachés y los reciben de vuelta; los
//! bloques grandes son corridas de spans.
//!
//! Devolver memoria al kernel por antigüedad (doc 31, como el release de TCMalloc y el intervalo de
//! Scudo): un span chico que se queda sin bloques afuera, o una corrida grande liberada, NO se devuelve
//! enseguida. Se anota en qué pasada de mantenimiento quedó así, y `mantener` (que corre sola desde los
//! caminos lentos cuando pasaron `PERIODO_MS`, o la llama quien quiera con `midland_alloc_mantener`) marca
//! con MADV_FREE lo que lleva `EDAD` pasadas o más sin usarse, y pasa los spans chicos a las corridas
//! libres (para cualquier clase o un bloque grande). Lo que se vuelve a usar antes no cuesta ninguna
//! syscall. Se cuenta en pasadas, no en ms, para no leer el reloj (una syscall: no hay vDSO) en cada span
//! que se vacía: como entre dos pasadas automáticas hay al menos `PERIODO_MS`, lo devuelto lleva al menos
//! `(EDAD - 1) · PERIODO_MS` sin usarse, y nunca menos aunque el proceso haya estado quieto.
use super::clases::{CLASES, NCLASES};
use core::sync::atomic::{AtomicBool, AtomicI64, AtomicU32, AtomicU64, AtomicU8, AtomicUsize, Ordering};
use midland_uapi::consts::*;
use midland_uapi::raw;

pub const SPAN_SHIFT: usize = 16;
pub const SPAN: usize = 1 << SPAN_SHIFT;
pub const ARENA: usize = 64 << 30;
pub const NSPANS: usize = ARENA >> SPAN_SHIFT;
pub const NADA: u32 = u32::MAX;
pub const ZONAS: usize = 3;
const PAGINA: usize = 4096;

pub const LIBRE: u32 = 0;
pub const CHICO: u32 = 1;
pub const GRANDE: u32 = 2;

/// La cabecera de un span en `cab`: estado en el byte 0, zona en el 1, clase en el 2.
#[inline(always)]
pub const fn cabecera(estado: u32, zona: usize, clase: usize) -> u32 {
    estado | (zona as u32) << 8 | (clase as u32) << 16
}

/// Lo que sólo usan los caminos lentos, por span.
#[repr(C)]
pub struct Resto {
    /// Grande: cuántos spans tiene la corrida. Corrida libre: su largo.
    pub n: AtomicU32,
    /// El siguiente en la lista (parciales de su central, o corridas libres).
    pub sig: AtomicU32,
    /// Chico: cuántos bloques están fuera del span.
    pub ocup: AtomicU32,
    pub en_lista: AtomicU8,
    /// Corrida libre: 1 si ya se marcó con MADV_FREE; 0 si su memoria sigue como la dejó el usuario.
    pub limpia: AtomicU8,
    /// Desde qué pasada de mantenimiento (`PASADA`) el span chico no tiene bloques afuera, o la corrida
    /// está libre sin limpiar.
    pub desde: AtomicU32,
}
const RESTO: usize = core::mem::size_of::<Resto>();
const _: () = assert!(RESTO == 20);

type Bitmap = [AtomicU64; 64];
// Las columnas, una detrás de la otra en el mismo mapping.
const OFF_CAB: usize = 0;
const OFF_RESTO: usize = OFF_CAB + NSPANS * 4;
const OFF_VIVO: usize = OFF_RESTO + NSPANS * RESTO;
/// Doc 31, feature `vivo-bytes`: `vivo` con un byte por bloque en vez de un bit (4096 bytes por span). Un
/// byte se lee y se escribe con un mov común, sin RMW con `lock`: los bloques vecinos no se pisan. Lo que
/// pierde: dos `free` del mismo bloque a la vez en dos hilos pueden pasar los dos (una carrera), mientras
/// que con el bit y `lock` uno de los dos aborta.
pub const VIVO_BYTES: bool = cfg!(feature = "vivo-bytes");
const VIVO_SPAN: usize = if VIVO_BYTES { 4096 } else { 512 };
const OFF_OCUPADO: usize = OFF_VIVO + NSPANS * VIVO_SPAN;
const TABLA: usize = OFF_OCUPADO + NSPANS * 512;
const _: () = assert!(TABLA % PAGINA == 0 && OFF_VIVO % 64 == 0);

/// Un lock de espera activa que cede la CPU: sólo protege los caminos lentos (las centrales y la arena).
pub struct Lock(AtomicBool);
impl Lock {
    pub const fn new() -> Lock {
        Lock(AtomicBool::new(false))
    }
    pub fn lock(&self) {
        let mut n = 0u32;
        while self.0.compare_exchange_weak(false, true, Ordering::Acquire, Ordering::Relaxed).is_err() {
            n += 1;
            if n > 64 {
                unsafe { raw::sched_yield() };
            } else {
                core::hint::spin_loop();
            }
        }
    }
    pub fn unlock(&self) {
        self.0.store(false, Ordering::Release);
    }
}

struct Central {
    lock: Lock,
    parciales: AtomicU32,
}
static CENTRAL: [[Central; NCLASES]; ZONAS] =
    [const { [const { Central { lock: Lock::new(), parciales: AtomicU32::new(NADA) } }; NCLASES] }; ZONAS];
static ARENA_LOCK: Lock = Lock::new();
static BUMP: AtomicUsize = AtomicUsize::new(0);
static LIBRES: AtomicU32 = AtomicU32::new(NADA);
/// Antes de arrancar vale 1 << 63 (la mitad del kernel): ningún puntero de usuario cae en
/// `[BASE, BASE + ARENA)`, así que el free rápido no pregunta si el allocator arrancó (doc 31).
static BASE: AtomicUsize = AtomicUsize::new(1 << 63);
static META: AtomicUsize = AtomicUsize::new(0);
pub static META_BYTES: AtomicUsize = AtomicUsize::new(0);
/// Lo que devolvió el kernel en el arranque (0 o -errno): MADV_HUGEPAGE, MADV_GUARD_INSTALL, mseal.
pub static R_HUGEPAGE: AtomicI64 = AtomicI64::new(1);
pub static R_GUARDA: AtomicI64 = AtomicI64::new(1);
pub static R_MSEAL: AtomicI64 = AtomicI64::new(1);
pub static R_DONTDUMP: AtomicI64 = AtomicI64::new(1);

/// Las huge pages (doc 31): la arena está alineada a 2 MiB y con MADV_HUGEPAGE. Para que el kernel
/// pueda poner una huge page en el fallo de página, el VMA tiene que cubrir los 2 MiB enteros con los mismos
/// flags; antes, MADV_DODUMP span por span (64 KiB) partía la arena en VMAs que no los cubrían (medido:
/// 2 MiB en huge pages de 107 MiB vivos). Ahora un span que pasa a usarse devuelve a los volcados su región
/// de 2 MiB entera, una sola vez (`DUMP`, un bit por región): el core lleva a lo sumo 2 MiB por región
/// usada, y hay una syscall por región en vez de una por span.
pub const HUGE: usize = 2 << 20;
const REGIONES: usize = ARENA / HUGE;
static DUMP: [AtomicU64; REGIONES / 64] = [const { AtomicU64::new(0) }; REGIONES / 64];

/// Un span que pasa a usarse vuelve a los volcados de memoria (la arena está en MADV_DONTDUMP), con su
/// región de 2 MiB.
fn usar(i: usize, n: usize) {
    let (r0, r1) = ((i * SPAN) / HUGE, ((i + n) * SPAN - 1) / HUGE);
    for r in r0..=r1 {
        let bit = 1u64 << (r % 64);
        if DUMP[r / 64].load(Ordering::Relaxed) & bit != 0 {
            continue;
        }
        if DUMP[r / 64].fetch_or(bit, Ordering::Relaxed) & bit == 0 {
            unsafe { raw::madvise((base() + r * HUGE) as u64, HUGE as u64, MADV_DODUMP as i32) };
        }
    }
}

/// Un mapping anónimo de `len` bytes; 0 si falla.
pub fn mapear(len: usize, noreserve: bool) -> usize {
    let flags = MAP_PRIVATE | MAP_ANONYMOUS | if noreserve { MAP_NORESERVE } else { 0 };
    let p = unsafe { raw::mmap(0, len as u64, (PROT_READ | PROT_WRITE) as u64, flags as u64, u64::MAX, 0) };
    if p < 0 { 0 } else { p as usize }
}

/// Reserva la arena y la tabla. false si el kernel no dio la memoria.
pub fn iniciar() -> bool {
    let r = mapear(ARENA + HUGE, true);
    if r == 0 {
        return false;
    }
    let base = (r + HUGE - 1) & !(HUGE - 1);
    // `medir-sin-huge` (sólo para medir cuánto dan las huge pages): lo contrario.
    let consejo = if cfg!(feature = "medir-sin-huge") { MADV_NOHUGEPAGE } else { MADV_HUGEPAGE };
    R_HUGEPAGE.store(unsafe { raw::madvise(base as u64, ARENA as u64, consejo as i32) } as i64, Ordering::Relaxed);
    // Fuera de los volcados de memoria: medido, un proceso que aborta con 64 GiB reservados le manda al
    // core (por el pipe de systemd-coredump, que no salta lo vacío) decenas de GB y queda colgado
    // escribiéndolo. Cada span que se usa vuelve al core con MADV_DODUMP (`usar`).
    R_DONTDUMP.store(unsafe { raw::madvise(base as u64, ARENA as u64, MADV_DONTDUMP as i32) } as i64, Ordering::Relaxed);
    // La tabla, con una página de guarda al final, sellada.
    let bytes = TABLA;
    let m = mapear(bytes + PAGINA, true);
    if m == 0 {
        return false;
    }
    R_GUARDA.store(unsafe { raw::madvise((m + bytes) as u64, PAGINA as u64, MADV_GUARD_INSTALL as i32) } as i64, Ordering::Relaxed);
    // La tabla reserva ~1 GiB: tampoco va al core (antes del sello).
    unsafe { raw::madvise(m as u64, bytes as u64, MADV_DONTDUMP as i32) };
    R_MSEAL.store(unsafe { raw::mseal(m as u64, (bytes + PAGINA) as u64, 0) } as i64, Ordering::Relaxed);
    META_BYTES.store(bytes, Ordering::Relaxed);
    META.store(m, Ordering::Release);
    // La base, al final: un puntero en la arena lee la tabla, que ya está.
    BASE.store(base, Ordering::Release);
    true
}

#[inline(always)]
pub fn base() -> usize {
    BASE.load(Ordering::Acquire)
}
#[inline(always)]
fn columna<T>(off: usize, i: usize) -> &'static T {
    unsafe { &*((META.load(Ordering::Relaxed) + off) as *const T).add(i) }
}
/// La cabecera del span `i` (estado, zona y clase; ver `cabecera`).
#[inline(always)]
pub fn cab(i: usize) -> &'static AtomicU32 {
    columna(OFF_CAB, i)
}
#[inline(always)]
pub fn resto(i: usize) -> &'static Resto {
    columna(OFF_RESTO, i)
}
#[inline(always)]
pub fn vivo(i: usize) -> &'static Bitmap {
    columna(OFF_VIVO, i)
}
/// `vivo` en bytes (sólo con `VIVO_BYTES`).
#[inline(always)]
pub fn vivo_b(i: usize) -> &'static [AtomicU8; 4096] {
    columna(OFF_VIVO, i)
}
#[inline(always)]
pub fn ocupado(i: usize) -> &'static Bitmap {
    columna(OFF_OCUPADO, i)
}
pub fn meta_base() -> usize {
    META.load(Ordering::Relaxed)
}
/// El span de una dirección, si está en la arena.
#[inline]
pub fn span_de(p: usize) -> Option<usize> {
    let b = base();
    if p >= b && p < b + ARENA { Some((p - b) >> SPAN_SHIFT) } else { None }
}
#[inline(always)]
pub fn dir_span(i: usize) -> usize {
    base() + (i << SPAN_SHIFT)
}

/// `n` spans seguidos: de las corridas libres (primera que alcance) o de la punta.
pub fn spans(n: usize) -> Option<usize> {
    ARENA_LOCK.lock();
    let mut prev = NADA;
    let mut s = LIBRES.load(Ordering::Relaxed);
    while s != NADA {
        let m = resto(s as usize);
        let largo = m.n.load(Ordering::Relaxed) as usize;
        let sig = m.sig.load(Ordering::Relaxed);
        if largo >= n {
            let reemplazo = if largo > n {
                // El resto de la corrida queda en la lista, en el lugar de ésta (con su antigüedad).
                let r = s as usize + n;
                resto(r).n.store((largo - n) as u32, Ordering::Relaxed);
                resto(r).sig.store(sig, Ordering::Relaxed);
                resto(r).limpia.store(m.limpia.load(Ordering::Relaxed), Ordering::Relaxed);
                resto(r).desde.store(m.desde.load(Ordering::Relaxed), Ordering::Relaxed);
                r as u32
            } else {
                sig
            };
            if prev == NADA {
                LIBRES.store(reemplazo, Ordering::Relaxed);
            } else {
                resto(prev as usize).sig.store(reemplazo, Ordering::Relaxed);
            }
            ARENA_LOCK.unlock();
            return Some(s as usize);
        }
        prev = s;
        s = sig;
    }
    let i = BUMP.load(Ordering::Relaxed);
    if i + n > NSPANS {
        ARENA_LOCK.unlock();
        return None;
    }
    BUMP.store(i + n, Ordering::Relaxed);
    ARENA_LOCK.unlock();
    Some(i)
}

/// Devuelve una corrida a la lista de libres. Con `limpiar`, su memoria va al kernel ya con MADV_FREE (la
/// toma si le hace falta; si no, la deja, y volver a usarla no cuesta un fallo de página); sin él, queda
/// como está y `mantener` la limpia si nadie la usa en `EDAD_MS`.
pub fn devolver(i: usize, n: usize, limpiar: bool) {
    if limpiar {
        unsafe { raw::madvise(dir_span(i) as u64, (n * SPAN) as u64, MADV_FREE as i32) };
    }
    a_libres(i, n, limpiar, PASADA.load(Ordering::Relaxed));
}

/// Pone la corrida en la lista de libres, con su estado de limpieza y su antigüedad.
fn a_libres(i: usize, n: usize, limpia: bool, desde: u32) {
    cab(i).store(LIBRE, Ordering::Release);
    let m = resto(i);
    m.limpia.store(limpia as u8, Ordering::Relaxed);
    m.desde.store(desde, Ordering::Relaxed);
    ARENA_LOCK.lock();
    m.n.store(n as u32, Ordering::Relaxed);
    m.sig.store(LIBRES.load(Ordering::Relaxed), Ordering::Relaxed);
    LIBRES.store(i as u32, Ordering::Relaxed);
    ARENA_LOCK.unlock();
}

/// Cada cuánto, como mínimo, corre una pasada automática, y cuántas pasadas tiene que estar sin usarse un
/// span para volver al kernel: entre 750 ms y 1 s (Scudo usa 1 s de intervalo).
pub const PERIODO_MS: u32 = 250;
pub const EDAD: u32 = 4;
/// Cuántas pasadas de mantenimiento hubo (automáticas y pedidas).
pub static PASADA: AtomicU32 = AtomicU32::new(0);

/// Milisegundos de CLOCK_MONOTONIC_COARSE (sin vDSO: es una syscall; los caminos rápidos no lo llaman).
pub fn ahora_ms() -> u32 {
    let mut ts: midland_uapi::types::__kernel_timespec = unsafe { core::mem::zeroed() };
    unsafe { raw::clock_gettime(CLOCK_MONOTONIC_COARSE as i32, &mut ts) };
    (ts.tv_sec as u64 * 1000 + ts.tv_nsec as u64 / 1_000_000) as u32
}

static TICS: AtomicU32 = AtomicU32::new(0);
static PROXIMO: AtomicU32 = AtomicU32::new(0);
static MANTENIENDO: AtomicBool = AtomicBool::new(false);

/// Desde los caminos lentos, SIN ningún lock tomado: cada 64 llamadas mira el reloj, y si pasó
/// `PERIODO_MS` desde la última vez, mantiene (un solo hilo a la vez; los demás siguen de largo).
pub fn quizas_mantener() {
    if TICS.fetch_add(1, Ordering::Relaxed) % 64 != 0 {
        return;
    }
    let t = ahora_ms();
    if (t.wrapping_sub(PROXIMO.load(Ordering::Relaxed)) as i32) < 0 {
        return;
    }
    if MANTENIENDO.swap(true, Ordering::Acquire) {
        return;
    }
    PROXIMO.store(t.wrapping_add(PERIODO_MS), Ordering::Relaxed);
    mantener(EDAD);
    MANTENIENDO.store(false, Ordering::Release);
}

/// Una pasada: lo que lleva `edad` pasadas o más sin usarse vuelve al kernel (MADV_FREE): los spans chicos
/// sin bloques afuera salen de su central y pasan a las corridas libres, y las corridas libres sin limpiar
/// se limpian. Devuelve cuántos spans devolvió. Con `edad` 0, todo (es `recortar`).
pub fn mantener(edad: u32) -> usize {
    let t = PASADA.fetch_add(1, Ordering::Relaxed).wrapping_add(1);
    let viejo = |desde: u32| t.wrapping_sub(desde) >= edad;
    let mut n = 0;
    for z in 0..ZONAS {
        for cl in 0..NCLASES {
            let c = &CENTRAL[z][cl];
            c.lock.lock();
            let mut prev = NADA;
            let mut s = c.parciales.load(Ordering::Relaxed);
            while s != NADA {
                let m = resto(s as usize);
                let sig = m.sig.load(Ordering::Relaxed);
                let desde = m.desde.load(Ordering::Relaxed);
                if m.ocup.load(Ordering::Relaxed) == 0 && viejo(desde) {
                    if prev == NADA {
                        c.parciales.store(sig, Ordering::Relaxed);
                    } else {
                        resto(prev as usize).sig.store(sig, Ordering::Relaxed);
                    }
                    m.en_lista.store(0, Ordering::Relaxed);
                    // Sin limpiar todavía, con su antigüedad: lo limpia la segunda parte, junto con sus
                    // vecinos (un MADV_FREE por tramo seguido, no uno por span: ver abajo).
                    a_libres(s as usize, 1, false, desde);
                } else {
                    prev = s;
                }
                s = sig;
            }
            c.lock.unlock();
        }
    }
    // Las corridas libres sin limpiar. Se juntan las que están una al lado de la otra y se marca cada tramo
    // con UN MADV_FREE: si el tramo cubre una huge page entera, el kernel la marca entera sin partirla
    // (`madvise_free_huge_pmd`); de a 64 KiB, la partía (medido, doc 31). El madvise va con el lock de la
    // arena tomado, para que nadie tome la corrida y escriba en ella antes de que el kernel la marque
    // (MADV_FREE después de escribir perdería lo escrito si el kernel la toma). Hasta 1024 corridas por
    // pasada; lo demás, en la próxima.
    let mut cola = [0u64; 1024];
    loop {
        let mut k = 0;
        ARENA_LOCK.lock();
        let mut s = LIBRES.load(Ordering::Relaxed);
        while s != NADA && k < cola.len() {
            let m = resto(s as usize);
            if m.limpia.load(Ordering::Relaxed) == 0 && viejo(m.desde.load(Ordering::Relaxed)) {
                cola[k] = (s as u64) << 32 | m.n.load(Ordering::Relaxed) as u64;
                k += 1;
            }
            s = m.sig.load(Ordering::Relaxed);
        }
        let cola = &mut cola[..k];
        cola.sort_unstable();
        let mut j = 0;
        while j < cola.len() {
            let (ini, mut fin) = ((cola[j] >> 32) as usize, 0);
            while j < cola.len() && (cola[j] >> 32) as usize == ini + fin {
                let largo = (cola[j] & 0xffff_ffff) as usize;
                resto(ini + fin).limpia.store(1, Ordering::Relaxed);
                fin += largo;
                j += 1;
            }
            unsafe { raw::madvise(dir_span(ini) as u64, (fin * SPAN) as u64, MADV_FREE as i32) };
            n += fin;
        }
        ARENA_LOCK.unlock();
        if k < 1024 {
            break;
        }
    }
    n
}

pub fn bloques(clase: usize) -> usize {
    SPAN / CLASES[clase] as usize
}

/// Un span nuevo para la central (zona, clase): bitmaps en cero, y en `ocupado` los bits de más allá
/// del último bloque prendidos (así el recorrido nunca los entrega).
fn span_nuevo(zona: usize, clase: usize) -> Option<usize> {
    let s = spans(1)?;
    usar(s, 1);
    let nb = bloques(clase);
    let (v, o) = (vivo(s), ocupado(s));
    if VIVO_BYTES {
        vivo_b(s).iter().for_each(|x| x.store(0, Ordering::Relaxed));
    }
    for w in 0..64 {
        if !VIVO_BYTES {
            v[w].store(0, Ordering::Relaxed);
        }
        let lo = w * 64;
        let x = if lo >= nb { u64::MAX } else if lo + 64 <= nb { 0 } else { u64::MAX << (nb - lo) };
        o[w].store(x, Ordering::Relaxed);
    }
    let m = resto(s);
    m.ocup.store(0, Ordering::Relaxed);
    m.en_lista.store(0, Ordering::Relaxed);
    cab(s).store(cabecera(CHICO, zona, clase), Ordering::Release);
    Some(s)
}

/// Saca hasta `out.len()` bloques de la central (zona, clase). Devuelve cuántos.
pub fn sacar(zona: usize, clase: usize, out: &mut [usize]) -> usize {
    let c = &CENTRAL[zona][clase];
    let tam = CLASES[clase] as usize;
    let nb = bloques(clase);
    c.lock.lock();
    let mut k = 0;
    while k < out.len() {
        let mut s = c.parciales.load(Ordering::Relaxed);
        if s == NADA {
            let Some(n) = span_nuevo(zona, clase) else { break };
            resto(n).sig.store(NADA, Ordering::Relaxed);
            resto(n).en_lista.store(1, Ordering::Relaxed);
            c.parciales.store(n as u32, Ordering::Relaxed);
            s = n as u32;
        }
        let m = resto(s as usize);
        let o = ocupado(s as usize);
        let d = dir_span(s as usize);
        'span: for w in 0..64 {
            let mut v = o[w].load(Ordering::Relaxed);
            while v != u64::MAX {
                let b = (!v).trailing_zeros() as usize;
                v |= 1 << b;
                out[k] = d + (w * 64 + b) * tam;
                k += 1;
                if k == out.len() {
                    o[w].store(v, Ordering::Relaxed);
                    break 'span;
                }
            }
            o[w].store(v, Ordering::Relaxed);
        }
        let nuevos = o.iter().map(|w| w.load(Ordering::Relaxed).count_ones() as usize).sum::<usize>() - (64 * 64 - nb);
        m.ocup.store(nuevos as u32, Ordering::Relaxed);
        if nuevos == nb {
            // Lleno: sale de la lista de parciales.
            c.parciales.store(m.sig.load(Ordering::Relaxed), Ordering::Relaxed);
            m.en_lista.store(0, Ordering::Relaxed);
        }
    }
    c.lock.unlock();
    k
}

/// Devuelve bloques a su span (vuelven a estar disponibles para la central).
pub fn meter(zona: usize, clase: usize, ps: &[usize]) {
    let c = &CENTRAL[zona][clase];
    c.lock.lock();
    for &p in ps {
        let s = (p - base()) >> SPAN_SHIFT;
        let m = resto(s);
        let b = super::clases::indice(p - dir_span(s), clase);
        ocupado(s)[b / 64].fetch_and(!(1 << (b % 64)), Ordering::Relaxed);
        if m.ocup.fetch_sub(1, Ordering::Relaxed) == 1 {
            // Quedó vacío: desde esta pasada (mantener lo devuelve si sigue así EDAD pasadas).
            m.desde.store(PASADA.load(Ordering::Relaxed), Ordering::Relaxed);
        }
        if m.en_lista.load(Ordering::Relaxed) == 0 {
            m.sig.store(c.parciales.load(Ordering::Relaxed), Ordering::Relaxed);
            c.parciales.store(s as u32, Ordering::Relaxed);
            m.en_lista.store(1, Ordering::Relaxed);
        }
    }
    c.lock.unlock();
}

/// Todo lo que está sin usarse vuelve al kernel ya, sin esperar la antigüedad: los spans chicos sin
/// bloques afuera y las corridas libres sin limpiar (MADV_FREE). Devuelve cuántos spans.
pub fn recortar() -> usize {
    mantener(0)
}

/// Una corrida para un bloque grande de `bytes` (alineado a span).
pub fn grande(zona: usize, bytes: usize) -> usize {
    let n = bytes.div_ceil(SPAN).max(1);
    let Some(s) = spans(n) else { return 0 };
    usar(s, n);
    resto(s).n.store(n as u32, Ordering::Relaxed);
    cab(s).store(cabecera(GRANDE, zona, 0), Ordering::Release);
    dir_span(s)
}
