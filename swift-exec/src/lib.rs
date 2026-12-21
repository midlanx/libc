//! El ejecutor global de Swift Concurrency sobre hilos de Midland (RFC 0001 §11, paso 4).
//!
//! **Cómo se engancha, sin parchear el runtime de Swift 6.3.3:** la app declara
//! `DefaultExecutorFactory = MidlandExecutorFactory` (swift/MidlandExecutor.swift) y el runtime manda
//! acá todo lo que antes iba a libdispatch: los jobs globales, los de `Task.sleep` y los del
//! principal; el `main` asíncrono drena la cola del principal en `MainExecutor.run()`, sin
//! `dispatch_main` (ver el comentario de MidlandExecutor.swift, con las líneas del runtime).
//!
//! **Qué hay acá:** las colas (la global y la del principal, FIFO, con mutex y una palabra futex),
//! `N` hilos de Midland (uno por CPU) que corren la global con `swift_job_run` sobre el ejecutor
//! genérico (como libdispatch, GlobalExecutor.cpp:120; el puente de la convención de Swift está en
//! c/swiftcall.c), un hilo de Midland para los plazos (futex con timeout), y el `main` de C: arranca
//! todo y corre el `main` de Swift (compilado con `-entry-point-function-name midland_swift_main`)
//! en un hilo de Midland.
//!
//! **Los hilos propios:** cada hilo del ejecutor anota su tid en `PROPIOS` al arrancar, y
//! `midland_exec_hilos_ajenos` cuenta los del proceso (`/proc/self/task`) que no están ahí ni son el
//! principal (tid = pid): por ejemplo, uno de libdispatch. Además se nombran (`PR_SET_NAME`):
//! `midland-exec` los trabajadores, `midland-plazos` el de plazos, `midland-main` el del `main` de
//! Swift. **El nombre solo no alcanza** (medido en el control del paso 4): un hilo nuevo hereda el
//! `comm` del que lo crea, y libdispatch crea los suyos desde un trabajador, así que también se
//! llaman `midland-exec`. Por eso el criterio es el tid.
#![no_std]

use core::ffi::c_void;
use core::sync::atomic::{AtomicBool, AtomicI32, AtomicU32, AtomicUsize, Ordering::SeqCst};
use midland_kernel::sync::{futex_wait, futex_wake, Mutex};
use midland_kernel::thread;
use midland_uapi::raw;
use midland_uapi::types::__kernel_timespec;

unsafe extern "C" {
    fn midland_exec_run_job(job: *mut c_void);
    /// El `main` de Swift (compilado con `-entry-point-function-name midland_swift_main`).
    fn midland_swift_main(argc: i32, argv: *mut *mut i8, envp: *mut *mut i8) -> i32;
}

// ---- falla ruidosa ----

/// Una syscall cruda (x86_64), para las que midland-uapi no genera (`prctl`, `getpid`).
unsafe fn sc(n: isize, a: usize, b: usize, c: usize) -> isize {
    let r: isize;
    unsafe {
        core::arch::asm!("syscall", inlateout("rax") n => r, in("rdi") a, in("rsi") b, in("rdx") c,
                         lateout("rcx") _, lateout("r11") _, options(nostack));
    }
    r
}
const SYS_GETPID: isize = 39;
const SYS_PRCTL: isize = 157;
const PR_SET_NAME: usize = 15;

/// Los tids de los hilos del ejecutor (trabajadores ≤ 64, plazos y main de Swift).
static PROPIOS: [AtomicI32; 66] = [const { AtomicI32::new(0) }; 66];
static N_PROPIOS: AtomicUsize = AtomicUsize::new(0);

/// Nombra el hilo que llama (`comm`, hasta 15 bytes más el 0) y anota su tid como propio.
fn nombrar(nombre: &[u8]) {
    let i = N_PROPIOS.fetch_add(1, SeqCst);
    if i >= PROPIOS.len() {
        morir(b"midland-swift-exec: demasiados hilos propios\n");
    }
    PROPIOS[i].store(unsafe { raw::gettid() } as i32, SeqCst);
    let mut b = [0u8; 16];
    let n = nombre.len().min(15);
    b[..n].copy_from_slice(&nombre[..n]);
    unsafe { sc(SYS_PRCTL, PR_SET_NAME, b.as_ptr() as usize, 0) };
}

fn decir(m: &[u8]) {
    unsafe { raw::write(2, m.as_ptr(), m.len() as u64) };
}
fn morir(m: &[u8]) -> ! {
    decir(m);
    // SIGABRT al propio hilo (tgkill), y si no, exit_group(134).
    unsafe {
        let pid = sc(SYS_GETPID, 0, 0, 0);
        sc(234, pid as usize, raw::gettid() as usize, 6); // tgkill(pid, tid, SIGABRT)
        raw::exit_group(134)
    }
}

#[cfg(feature = "panic-propio")]
#[panic_handler]
fn panic(_: &core::panic::PanicInfo) -> ! {
    morir(b"midland-swift-exec: panic\n")
}

// ---- una cola FIFO de jobs, con su palabra futex ----

const CAP: usize = 1 << 16;

struct Ring {
    buf: [usize; CAP],
    head: usize,
    len: usize,
}

struct Cola {
    ring: Mutex<Ring>,
    /// Cambia en cada push: quien duerme espera que deje de valer lo que leyó.
    seq: AtomicU32,
    durmiendo: AtomicU32,
    /// La del principal: duerme en epoll (el eventfd de la cola más los fds de la app), no en el futex.
    por_epoll: bool,
}

impl Cola {
    const fn new() -> Cola {
        Cola::con(false)
    }

    const fn con(por_epoll: bool) -> Cola {
        Cola {
            ring: Mutex::new(Ring { buf: [0; CAP], head: 0, len: 0 }),
            seq: AtomicU32::new(0),
            durmiendo: AtomicU32::new(0),
            por_epoll,
        }
    }

    fn push(&self, job: *mut c_void) {
        {
            let mut r = self.ring.lock();
            if r.len == CAP {
                drop(r);
                morir(b"midland-swift-exec: cola de jobs llena (65536)\n");
            }
            let i = (r.head + r.len) % CAP;
            r.buf[i] = job as usize;
            r.len += 1;
        }
        self.seq.fetch_add(1, SeqCst);
        if self.durmiendo.load(SeqCst) > 0 {
            if self.por_epoll {
                despertar_epoll();
            } else {
                futex_wake(&self.seq, 1);
            }
        }
    }

    fn pop(&self) -> Option<*mut c_void> {
        let mut r = self.ring.lock();
        if r.len == 0 {
            return None;
        }
        let j = r.buf[r.head];
        r.head = (r.head + 1) % CAP;
        r.len -= 1;
        Some(j as *mut c_void)
    }

    /// El próximo job; duerme si no hay. (Anota que duerme ANTES de leer `seq` y volver a mirar:
    /// o ve el job, o el que lo empuja lo ve dormido y lo despierta.)
    fn tomar(&self) -> *mut c_void {
        if self.por_epoll {
            return self.tomar_epoll();
        }
        loop {
            if let Some(j) = self.pop() {
                return j;
            }
            self.durmiendo.fetch_add(1, SeqCst);
            let s = self.seq.load(SeqCst);
            if let Some(j) = self.pop() {
                self.durmiendo.fetch_sub(1, SeqCst);
                return j;
            }
            futex_wait(&self.seq, s);
            self.durmiendo.fetch_sub(1, SeqCst);
        }
    }
}

impl Cola {
    /// La espera del principal: el próximo job, y mientras no hay, `epoll_wait` sobre el eventfd de la
    /// cola y los fds que registró la app (`midland_exec_esperar_fd`). Un fd listo corre su callback acá,
    /// en el hilo del principal y fuera de un job (el de Swift reanuda una continuación, que vuelve a esta
    /// cola). Mismo orden que el futex: anota que duerme ANTES de volver a mirar; un push que lo ve dormido
    /// escribe el eventfd, que queda legible hasta que se lee (no se pierde).
    fn tomar_epoll(&self) -> *mut c_void {
        let ep = EPFD.load(SeqCst);
        loop {
            if let Some(j) = self.pop() {
                return j;
            }
            self.durmiendo.fetch_add(1, SeqCst);
            if let Some(j) = self.pop() {
                self.durmiendo.fetch_sub(1, SeqCst);
                return j;
            }
            let mut evs = [EpollEvent { events: 0, data: 0 }; 16];
            let n = unsafe { sc4(SYS_EPOLL_WAIT, ep as usize, evs.as_mut_ptr() as usize, evs.len(), usize::MAX) }; // timeout -1
            self.durmiendo.fetch_sub(1, SeqCst);
            if n == -4 {
                continue; // EINTR
            }
            if n < 0 {
                morir(b"midland-swift-exec: epoll_wait del principal fall\xc3\xb3\n");
            }
            for e in &evs[..n as usize] {
                let (dato, eventos) = (e.data, e.events);
                if dato == 0 {
                    let mut v = 0u64;
                    unsafe { sc(SYS_READ, EVFD.load(SeqCst) as usize, &mut v as *mut u64 as usize, 8) };
                    continue;
                }
                let (cb, ctx) = {
                    let mut t = ESPERAS.lock();
                    let i = dato as usize - 1;
                    let x = t[i];
                    t[i] = Espera::LIBRE;
                    (x.cb, x.ctx)
                };
                if cb != 0 {
                    // SAFETY: lo registró midland_exec_esperar_fd con esa firma.
                    let f: extern "C" fn(*mut c_void, u32) = unsafe { core::mem::transmute(cb) };
                    f(ctx as *mut c_void, eventos);
                }
            }
        }
    }
}

static GLOBAL: Cola = Cola::new();
static MAIN: Cola = Cola::con(true);

// ---- el epoll del principal ----

const SYS_READ: isize = 0;
const SYS_WRITE: isize = 1;
const SYS_EPOLL_WAIT: isize = 232;
const SYS_EPOLL_CTL: isize = 233;
const SYS_EVENTFD2: isize = 290;
const SYS_EPOLL_CREATE1: isize = 291;
const EPOLL_CTL_ADD: usize = 1;
const EPOLL_CTL_MOD: usize = 3;
const EPOLLIN: u32 = 1;
const EPOLLONESHOT: u32 = 1 << 30;
const EEXIST: isize = 17;
const EBUSY: i32 = 16;
const ENOSPC: i32 = 28;

/// `struct epoll_event` de x86_64: empaquetado (12 bytes).
#[repr(C, packed)]
#[derive(Clone, Copy)]
struct EpollEvent {
    events: u32,
    data: u64,
}

static EPFD: AtomicI32 = AtomicI32::new(-1);
static EVFD: AtomicI32 = AtomicI32::new(-1);

/// Una espera registrada: el fd y el callback de un solo disparo.
#[derive(Clone, Copy)]
struct Espera {
    fd: i32,
    cb: usize,
    ctx: usize,
}
impl Espera {
    const LIBRE: Espera = Espera { fd: -1, cb: 0, ctx: 0 };
}
const NESPERAS: usize = 64;
static ESPERAS: Mutex<[Espera; NESPERAS]> = Mutex::new([Espera::LIBRE; NESPERAS]);

/// Un syscall de 4 argumentos (el cuarto en r10).
unsafe fn sc4(n: isize, a: usize, b: usize, c: usize, d: usize) -> isize {
    let r: isize;
    unsafe {
        core::arch::asm!("syscall", inlateout("rax") n => r, in("rdi") a, in("rsi") b, in("rdx") c, in("r10") d,
                         lateout("rcx") _, lateout("r11") _, options(nostack));
    }
    r
}

/// El epoll y el eventfd del principal (en midland_exec_start, antes de cualquier job).
fn crear_epoll() {
    let ep = unsafe { sc(SYS_EPOLL_CREATE1, 0o2000000, 0, 0) }; // EPOLL_CLOEXEC
    let ev = unsafe { sc(SYS_EVENTFD2, 0, 0o2000000 | 0o4000, 0) }; // EFD_CLOEXEC | EFD_NONBLOCK
    if ep < 0 || ev < 0 {
        morir(b"midland-swift-exec: no se pudo crear el epoll o el eventfd del principal\n");
    }
    let mut e = EpollEvent { events: EPOLLIN, data: 0 };
    if unsafe { sc4(SYS_EPOLL_CTL, ep as usize, EPOLL_CTL_ADD, ev as usize, &mut e as *mut _ as usize) } < 0 {
        morir(b"midland-swift-exec: epoll_ctl del eventfd\n");
    }
    EVFD.store(ev as i32, SeqCst);
    EPFD.store(ep as i32, SeqCst);
}

fn despertar_epoll() {
    let uno = 1u64;
    unsafe { sc(SYS_WRITE, EVFD.load(SeqCst) as usize, &uno as *const u64 as usize, 8) };
}

/// Espera, sin bloquear ningún hilo, a que `fd` tenga `eventos` (los de epoll: EPOLLIN = 1…): cuando
/// los tiene, el hilo del principal llama `cb(ctx, eventos)` una vez, fuera de un job. Una espera por
/// fd a la vez. Devuelve 0, `-EBUSY` si el fd ya tiene una, `-ENOSPC` si hay 64 pendientes, o el
/// `-errno` de epoll_ctl.
#[unsafe(no_mangle)]
pub extern "C" fn midland_exec_esperar_fd(fd: i32, eventos: u32, cb: extern "C" fn(*mut c_void, u32), ctx: *mut c_void) -> i32 {
    let ep = EPFD.load(SeqCst);
    if ep < 0 {
        morir(b"midland-swift-exec: midland_exec_esperar_fd antes de arrancar el ejecutor\n");
    }
    let i = {
        let mut t = ESPERAS.lock();
        if t.iter().any(|e| e.fd == fd && e.cb != 0) {
            return -EBUSY;
        }
        let Some(i) = t.iter().position(|e| e.cb == 0) else { return -ENOSPC };
        t[i] = Espera { fd, cb: cb as usize, ctx: ctx as usize };
        i
    };
    let mut e = EpollEvent { events: eventos | EPOLLONESHOT, data: i as u64 + 1 };
    let mut r = unsafe { sc4(SYS_EPOLL_CTL, ep as usize, EPOLL_CTL_ADD, fd as usize, &mut e as *mut _ as usize) };
    if r == -EEXIST {
        r = unsafe { sc4(SYS_EPOLL_CTL, ep as usize, EPOLL_CTL_MOD, fd as usize, &mut e as *mut _ as usize) };
    }
    if r < 0 {
        ESPERAS.lock()[i] = Espera::LIBRE;
        return r as i32;
    }
    0
}

// ---- los plazos ----

const TCAP: usize = 4096;
struct Plazos {
    d: [(u64, usize); TCAP],
    n: usize,
}
static PLAZOS: Mutex<Plazos> = Mutex::new(Plazos { d: [(0, 0); TCAP], n: 0 });
static PSEQ: AtomicU32 = AtomicU32::new(0);

const CLOCK_MONOTONIC: i32 = 1;

fn ahora(clock: i32) -> u64 {
    let mut ts = __kernel_timespec { tv_sec: 0, tv_nsec: 0 };
    unsafe { raw::clock_gettime(clock, &mut ts) };
    ts.tv_sec as u64 * 1_000_000_000 + ts.tv_nsec as u64
}

fn agregar_plazo(mono: u64, job: *mut c_void) {
    {
        let mut p = PLAZOS.lock();
        if p.n == TCAP {
            drop(p);
            morir(b"midland-swift-exec: demasiados plazos pendientes (4096)\n");
        }
        let n = p.n;
        p.d[n] = (mono, job as usize);
        p.n += 1;
    }
    PSEQ.fetch_add(1, SeqCst);
    futex_wake(&PSEQ, 1);
}

/// El hilo de los plazos: el más próximo, con futex y timeout; al vencer, va a la cola global.
fn hilo_plazos() -> ! {
    nombrar(b"midland-plazos");
    loop {
        let (vencido, espera, s) = {
            let mut p = PLAZOS.lock();
            let s = PSEQ.load(SeqCst);
            let mut min = usize::MAX;
            for i in 0..p.n {
                if min == usize::MAX || p.d[i].0 < p.d[min].0 {
                    min = i;
                }
            }
            let now = ahora(CLOCK_MONOTONIC);
            if min != usize::MAX && p.d[min].0 <= now {
                let j = p.d[min].1;
                let n = p.n - 1;
                p.d[min] = p.d[n];
                p.n = n;
                (Some(j), 0, s)
            } else if min != usize::MAX {
                (None, p.d[min].0 - now, s)
            } else {
                (None, u64::MAX, s)
            }
        };
        if let Some(j) = vencido {
            GLOBAL.push(j as *mut c_void);
            continue;
        }
        let ts = __kernel_timespec { tv_sec: (espera / 1_000_000_000) as i64, tv_nsec: (espera % 1_000_000_000) as i64 };
        let pts = if espera == u64::MAX { core::ptr::null() } else { &ts as *const __kernel_timespec };
        // FUTEX_WAIT | FUTEX_PRIVATE_FLAG, plazo relativo (CLOCK_MONOTONIC).
        unsafe { raw::futex(PSEQ.as_ptr(), 0 | 128, s, pts, core::ptr::null_mut(), 0) };
    }
}

// ---- lo que llama el lado de Swift (swift/MidlandExecutor.swift, include/midland_exec.h) ----

/// Cuántos jobs entraron por `midland_exec_push_delay` (Task.sleep y los `enqueue(after:/at:)`).
static N_PLAZOS: AtomicU32 = AtomicU32::new(0);

#[unsafe(no_mangle)]
pub extern "C" fn midland_exec_push_global(job: *mut c_void) {
    GLOBAL.push(job);
}
#[unsafe(no_mangle)]
pub extern "C" fn midland_exec_push_main(job: *mut c_void) {
    MAIN.push(job);
}
#[unsafe(no_mangle)]
pub extern "C" fn midland_exec_push_delay(ns: u64, job: *mut c_void) {
    N_PLAZOS.fetch_add(1, SeqCst);
    agregar_plazo(ahora(CLOCK_MONOTONIC).saturating_add(ns), job);
}
/// Cuántos plazos recibió el ejecutor desde que arrancó el proceso.
#[unsafe(no_mangle)]
pub extern "C" fn midland_exec_plazos() -> u32 {
    N_PLAZOS.load(SeqCst)
}

/// El próximo job de la cola del principal (bloquea): lo pide `MidlandMainExecutor.run()`.
#[unsafe(no_mangle)]
pub extern "C" fn midland_exec_take_main() -> *mut c_void {
    MAIN.tomar()
}

// ---- los hilos ----

fn trabajador() -> ! {
    nombrar(b"midland-exec");
    loop {
        let j = GLOBAL.tomar();
        unsafe { midland_exec_run_job(j) };
    }
}

/// CPUs que el proceso puede usar (sched_getaffinity), entre 1 y 64.
fn cpus() -> usize {
    let mut mask = [0u64; 16];
    let r: isize;
    unsafe {
        core::arch::asm!("syscall", inlateout("rax") 204isize => r, in("rdi") 0, in("rsi") core::mem::size_of_val(&mask),
                         in("rdx") mask.as_mut_ptr(), lateout("rcx") _, lateout("r11") _, options(nostack));
    }
    if r <= 0 {
        return 1;
    }
    let n: u32 = mask.iter().map(|w| w.count_ones()).sum();
    (n as usize).clamp(1, 64)
}

static ARRANCADO: AtomicBool = AtomicBool::new(false);
static NHILOS: AtomicU32 = AtomicU32::new(0);

/// Arranca los hilos del ejecutor (los trabajadores y el de plazos). Una vez.
#[unsafe(no_mangle)]
pub extern "C" fn midland_exec_start() {
    if ARRANCADO.swap(true, SeqCst) {
        return;
    }
    crear_epoll();
    let n = cpus();
    for _ in 0..n {
        match thread::spawn(|| -> () { trabajador() }) {
            Ok(h) => core::mem::forget(h), // viven hasta el exit_group del proceso
            Err(_) => morir(b"midland-swift-exec: no se pudo crear un hilo de Midland\n"),
        }
    }
    match thread::spawn(|| -> () { hilo_plazos() }) {
        Ok(h) => core::mem::forget(h),
        Err(_) => morir(b"midland-swift-exec: no se pudo crear el hilo de plazos\n"),
    }
    NHILOS.store(n as u32 + 1, SeqCst);
}

/// Cuántos hilos de Midland arrancó el ejecutor (trabajadores + plazos).
#[unsafe(no_mangle)]
pub extern "C" fn midland_exec_hilos() -> u32 {
    NHILOS.load(SeqCst)
}

/// La pila del hilo del `main` de Swift. Es la de omisión de midland-kernel (2 MiB); el principal
/// del proceso tiene 8 MiB (rlimit). Cuál va es pregunta abierta para William (paso 4, D7);
/// `midland_exec_pila_main_usada` mide cuánto se usó.
const PILA_MAIN: usize = 2 << 20;

/// El tid del hilo del `main` de Swift, y el tope de su pila (para medir el máximo usado).
static MAIN_TID: AtomicI32 = AtomicI32::new(0);
static MAIN_TOPE: AtomicUsize = AtomicUsize::new(0);

/// ¿El que llama es el hilo del `main` de Swift (el que corre `MidlandMainExecutor.run()`)?
#[unsafe(no_mangle)]
pub extern "C" fn midland_exec_es_hilo_main() -> bool {
    MAIN_TID.load(SeqCst) == unsafe { raw::gettid() } as i32
}

/// Bytes usados, como máximo, de la pila del hilo del `main` de Swift: la pila es un mapeo anónimo
/// nuevo (ceros), así que se busca, desde el fondo, la primera palabra distinta de 0. Cuenta de menos
/// si lo más hondo que se escribió fueron ceros. Sólo vale llamada desde ese hilo o después de que
/// arrancó.
#[unsafe(no_mangle)]
pub extern "C" fn midland_exec_pila_main_usada() -> usize {
    let tope = MAIN_TOPE.load(SeqCst);
    if tope == 0 {
        return 0;
    }
    // Una página más arriba del fondo: si `tope` quedó una página corto (la variable local de la que
    // sale estaba más abajo), el fondo calculado sería la página de guarda, y leerla da SIGSEGV. El
    // máximo medible queda en PILA_MAIN - 4096.
    let fondo = tope - PILA_MAIN + 4096;
    let mut p = fondo;
    while p < tope {
        if unsafe { core::ptr::read_volatile(p as *const u64) } != 0 {
            return tope - p;
        }
        p += 8;
    }
    0
}

/// ¿`tid` es uno de los hilos del ejecutor (trabajadores, plazos, main de Swift)?
#[unsafe(no_mangle)]
pub extern "C" fn midland_exec_es_propio(tid: i32) -> bool {
    let n = N_PROPIOS.load(SeqCst).min(PROPIOS.len());
    PROPIOS[..n].iter().any(|t| t.load(SeqCst) == tid)
}

/// El `envp` que el crt1 le pasó al `main` de C (Swift sin Foundation no tiene el entorno).
#[unsafe(no_mangle)]
pub extern "C" fn midland_exec_envp() -> *mut *mut i8 {
    ENVP.load(SeqCst)
}
static ENVP: core::sync::atomic::AtomicPtr<*mut i8> = core::sync::atomic::AtomicPtr::new(core::ptr::null_mut());

/// Los hilos del proceso que no son del ejecutor: ni el principal (tid = pid) ni uno de `PROPIOS`.
/// Imprime cada uno a stderr (tid y comm) y devuelve cuántos son.
/// Lee `/proc/self/task` con getdents64; -1 si no se puede leer (ruidoso).
#[unsafe(no_mangle)]
pub extern "C" fn midland_exec_hilos_ajenos() -> i32 {
    let pid = unsafe { sc(SYS_GETPID, 0, 0, 0) } as u32;
    let dir = unsafe { raw::openat(-100, b"/proc/self/task\0".as_ptr(), 0o200000 | 0o2000000, 0) }; // O_DIRECTORY|O_CLOEXEC
    if dir < 0 {
        decir(b"midland-swift-exec: no se pudo abrir /proc/self/task\n");
        return -1;
    }
    let mut buf = [0u8; 4096];
    let mut ajenos = 0;
    loop {
        let n = unsafe { raw::getdents64(dir as u32, buf.as_mut_ptr().cast(), buf.len() as u32) };
        if n <= 0 {
            break;
        }
        let mut o = 0usize;
        while o < n as usize {
            let reclen = u16::from_ne_bytes([buf[o + 16], buf[o + 17]]) as usize;
            let nombre = &buf[o + 19..o + reclen];
            let largo = nombre.iter().position(|&c| c == 0).unwrap_or(nombre.len());
            let nombre = &nombre[..largo];
            o += reclen;
            let mut tid = 0u32;
            if nombre.is_empty() || !nombre.iter().all(|c| c.is_ascii_digit()) {
                continue; // "." y ".."
            }
            for &c in nombre {
                tid = tid * 10 + (c - b'0') as u32;
            }
            if tid == pid {
                continue;
            }
            // /proc/self/task/<tid>/comm
            let mut ruta = [0u8; 64];
            let pre = b"/proc/self/task/";
            ruta[..pre.len()].copy_from_slice(pre);
            ruta[pre.len()..pre.len() + nombre.len()].copy_from_slice(nombre);
            let suf = b"/comm\0";
            ruta[pre.len() + nombre.len()..pre.len() + nombre.len() + suf.len()].copy_from_slice(suf);
            let fd = unsafe { raw::openat(-100, ruta.as_ptr(), 0o2000000, 0) };
            let mut comm = [0u8; 32];
            let mut l = 0usize;
            if fd >= 0 {
                let r = unsafe { raw::read(fd as u32, comm.as_mut_ptr(), comm.len() as u64) };
                unsafe { raw::close(fd as u32) };
                if r > 0 {
                    l = r as usize;
                    while l > 0 && comm[l - 1] == b'\n' {
                        l -= 1;
                    }
                }
            }
            let c = &comm[..l];
            let n = N_PROPIOS.load(SeqCst).min(PROPIOS.len());
            if PROPIOS[..n].iter().any(|t| t.load(SeqCst) as u32 == tid) {
                continue;
            }
            ajenos += 1;
            decir(b"midland-swift-exec: hilo ajeno al ejecutor: tid ");
            decir(nombre);
            decir(b", comm ");
            decir(c);
            decir(b"\n");
        }
    }
    unsafe { raw::close(dir as u32) };
    ajenos
}

struct Args(i32, *mut *mut i8, *mut *mut i8);
unsafe impl Send for Args {}

/// El `main` del proceso (lo llama el crt1 de la libc en su hilo principal): arranca el ejecutor y
/// corre el `main` de Swift en un hilo de Midland. El de Swift no vuelve cuando es asíncrono (drena
/// la cola del principal y el runtime llama a `exit()` al terminar); si vuelve, su valor es el del
/// proceso.
#[unsafe(no_mangle)]
pub extern "C" fn main(argc: i32, argv: *mut *mut i8, envp: *mut *mut i8) -> i32 {
    ENVP.store(envp, SeqCst);
    midland_exec_start();
    let a = Args(argc, argv, envp);
    let h = match thread::Builder::new().stack_size(PILA_MAIN).spawn(move || {
        let a = a;
        nombrar(b"midland-main");
        MAIN_TID.store(unsafe { raw::gettid() } as i32, SeqCst);
        // El tope de la pila: la página de arriba de una variable local (la pila arranca ahí).
        let marca = 0u8;
        MAIN_TOPE.store((&marca as *const u8 as usize).next_multiple_of(4096), SeqCst);
        unsafe { midland_swift_main(a.0, a.1, a.2) }
    }) {
        Ok(h) => h,
        Err(_) => morir(b"midland-swift-exec: no se pudo crear el hilo del main de Swift\n"),
    };
    h.join()
}
