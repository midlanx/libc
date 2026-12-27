// Overlay sobre el <pthread.h> de LLVM libc: agrega las variables de condición POSIX y lo que
// falta de los mutex.
//
// LLVM libc 22.1.8 trae pthread_condattr_* y los cnd_* de C11, pero no pthread_cond_t ni sus
// funciones, y C11 no tiene espera con timeout sobre un reloj elegible. Tampoco tiene
// pthread_mutex_trylock ni pthread_mutex_timedlock. libc++ (std::condition_variable,
// std::recursive_mutex, try_lock) y Mesa los necesitan. La implementación va directo a futex.
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <pthread.h>
#pragma clang diagnostic pop

#include <time.h>
// Como glibc: <pthread.h> hace visibles sched_yield y compañía (POSIX lo permite). libdispatch
// llama a sched_yield con sólo <pthread.h> (src/shims/yield.c).
#include <sched.h>

typedef struct {
  unsigned int __seq;  // Cambia en cada signal/broadcast; es la palabra del futex.
  clockid_t __clock;   // Reloj de pthread_cond_timedwait (CLOCK_REALTIME o CLOCK_MONOTONIC).
  int __pshared;       // Distinto de 0: se comparte entre procesos (futex no privado).
} pthread_cond_t;

#define PTHREAD_COND_INITIALIZER {0, CLOCK_REALTIME, 0}

__BEGIN_C_DECLS

int pthread_mutex_trylock(pthread_mutex_t *) __NOEXCEPT;
int pthread_mutex_timedlock(pthread_mutex_t *__restrict, const struct timespec *__restrict)
    __NOEXCEPT;

int pthread_cond_init(pthread_cond_t *__restrict, const pthread_condattr_t *__restrict) __NOEXCEPT;
int pthread_cond_destroy(pthread_cond_t *) __NOEXCEPT;
int pthread_cond_signal(pthread_cond_t *) __NOEXCEPT;
int pthread_cond_broadcast(pthread_cond_t *) __NOEXCEPT;
int pthread_cond_wait(pthread_cond_t *__restrict, pthread_mutex_t *__restrict);
int pthread_cond_timedwait(pthread_cond_t *__restrict, pthread_mutex_t *__restrict,
                           const struct timespec *__restrict);

// Política y prioridad de un thread (código de error, sin errno). Ver libc/rt/src/sched.rs.
int pthread_setschedparam(pthread_t, int, const struct sched_param *) __NOEXCEPT;
int pthread_getschedparam(pthread_t, int *__restrict, struct sched_param *__restrict) __NOEXCEPT;

// Los atributos de un thread vivo, con su stack. Ver libc/rt/src/otros.rs.
int pthread_getattr_np(pthread_t, pthread_attr_t *) __NOEXCEPT;

// Mismo prototipo que en <signal.h> (POSIX lo pone allá). Ver libc/rt/src/otros.rs.
int pthread_kill(pthread_t, int) __NOEXCEPT;

// Devuelve el código de error (0 si anduvo). Ver libc/rt/src/otros.rs.
int pthread_getcpuclockid(pthread_t, clockid_t *) __NOEXCEPT;

// En Linux todo hilo compite con todos los del sistema: PTHREAD_SCOPE_PROCESS da ENOTSUP. Ver src/proc/misc.c.
#ifndef PTHREAD_SCOPE_SYSTEM
#define PTHREAD_SCOPE_SYSTEM 0
#define PTHREAD_SCOPE_PROCESS 1
#endif
int pthread_attr_setscope(pthread_attr_t *, int) __NOEXCEPT;

__END_C_DECLS
