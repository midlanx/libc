//! El ABI del kernel que la isla usa y que NO está en la UAPI instalada de `midland-uapi` (viene de los headers
//! instalados con `make headers_install`: ahí no están `_NSIG` de x86_64, `TASK_COMM_LEN` ni `CPUCLOCK_*`, que son
//! de `include/linux/` y `arch/x86/include/asm/`). Es lo único del kernel que `libc/rt` escribe a mano, y cada
//! valor lo compara `libc/tests/uapi_fuente.c` con el FUENTE del kernel fijado: lee este archivo, una línea
//! `pub const NOMBRE: tipo = valor;` por constante (no cambiar el formato sin cambiar el test), y falla si algún
//! valor difiere o si no lo encuentra. Sin el árbol del kernel el test sale SKIP, nunca OK.

/// `_NSIG` (arch/x86/include/asm/signal.h, `#define _NSIG 64`): las señales, las de tiempo real incluidas. El
/// `NSIG` de los headers instalados vale 32, el número viejo.
pub const NSIG: i32 = 64;

/// `TASK_COMM_LEN` (include/linux/sched.h, `enum { TASK_COMM_LEN = 16 }`): el nombre de un hilo con su NUL, lo que
/// escribe `prctl(PR_GET_NAME)` y lo que cabe en `/proc/<pid>/task/<tid>/comm`.
pub const TASK_COMM_LEN: usize = 16;

/// `CPUCLOCK_SCHED` (include/linux/posix-timers_types.h): el reloj de CPU "scheduled".
pub const CPUCLOCK_SCHED: u32 = 2;

/// `CPUCLOCK_PERTHREAD_MASK` (include/linux/posix-timers_types.h): el reloj es de un hilo y no de un proceso.
pub const CPUCLOCK_PERTHREAD_MASK: u32 = 4;

/// `make_thread_cpuclock(tid, CPUCLOCK_SCHED)` (include/linux/posix-timers.h): `((~tid) << 3) | clock`, con
/// `clock | CPUCLOCK_PERTHREAD_MASK`. El `<< 3` lo verifica `uapi_fuente` como texto del inline del kernel.
pub const fn thread_cpuclock_sched(tid: i32) -> i32 {
    (((!(tid as u32)) << 3) | CPUCLOCK_SCHED | CPUCLOCK_PERTHREAD_MASK) as i32
}

/// `pthread_attr_t` de LLVM libc (`llvm-libc-types/pthread_attr_t.h`; lo compara `llvm_layout`).
#[repr(C)]
#[derive(Clone, Copy)]
pub struct PthreadAttr {
    pub detachstate: i32,
    pub stack: *mut core::ffi::c_void,
    pub stacksize: usize,
    pub guardsize: usize,
}
