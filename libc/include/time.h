
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <time.h>
#pragma clang diagnostic pop

#include "llvm-libc-types/clockid_t.h"

// itimerspec (POSIX): lo usan timerfd y los timers; LLVM libc 22.1.8 no lo define.
#ifndef __MIDLAND_ITIMERSPEC
#define __MIDLAND_ITIMERSPEC
struct itimerspec {
  struct timespec it_interval;
  struct timespec it_value;
};
#endif

__BEGIN_C_DECLS

// Resolución del reloj. Devuelve 0 o -1 con errno; `res` puede ser nullptr. Ver src/proc/sleep.c.
int clock_getres(clockid_t, struct timespec *) __NOEXCEPT;

// Flag de clock_nanosleep: el tiempo es absoluto contra el reloj elegido. Copia de TIMER_ABSTIME de <linux/time.h>,
// que no se puede incluir: redefine struct timespec (medido: "redefinition of 'timespec'").
// libc/tests/uapi_copias.c la compara con el header del kernel en un TU aparte.
#define TIMER_ABSTIME 1

// Como pthread_*: devuelve el código de error, no toca errno.
int clock_nanosleep(clockid_t, int, const struct timespec *, struct timespec *) __NOEXCEPT;

__END_C_DECLS
