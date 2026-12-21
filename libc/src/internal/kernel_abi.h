// Lo del ABI del kernel que la parte C no puede tomar de un header UAPI instalado: o porque el header no se instala
// (el valor vive en include/linux/ o en arch/x86/include/asm/, no en uapi) o porque choca con el de LLVM libc. El
// de libc/rt/src/abi.rs es el equivalente de la isla en Rust. Cada valor lo compara libc/tests/uapi_fuente.c con el
// FUENTE del kernel fijado (sin el árbol, sale SKIP).
#pragma once

// Tamaño del sigset del kernel, el último argumento de rt_sigprocmask, rt_sigsuspend y signalfd4: el kernel exige
// `sigsetsize == sizeof(sigset_t)` (kernel/signal.c), y su sigset_t es `unsigned long sig[_NSIG / 64]` con `_NSIG` 64
// en x86_64 (arch/x86/include/asm/signal.h): _NSIG / 8 = 8 bytes. Los headers INSTALADOS no sirven para medirlo:
// asm/signal.h de la UAPI trae el sigset viejo, con NSIG 32. Tampoco se puede incluir <asm/signal.h> junto a
// <signal.h> de LLVM libc (medido: "typedef redefinition with different types", sigset_t).
#define MIDLAND_KERNEL_SIGSETSIZE 8

// El kernel nunca devuelve como éxito un valor entre -MAX_ERRNO y -1 (include/linux/err.h; no es UAPI).
#define MIDLAND_MAX_ERRNO 4095

// El reloj de CPU de un hilo es MAKE_THREAD_CPUCLOCK(tid, CPUCLOCK_SCHED) = ((~tid) << 3) | CPUCLOCK_SCHED |
// CPUCLOCK_PERTHREAD_MASK (include/linux/posix-timers.h y posix-timers_types.h; no son UAPI).
#define MIDLAND_CPUCLOCK_SCHED 2
#define MIDLAND_CPUCLOCK_PERTHREAD_MASK 4
