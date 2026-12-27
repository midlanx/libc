
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <time.h>
#pragma clang diagnostic pop

#include "llvm-libc-types/clockid_t.h"

// itimerspec (POSIX): lo usan timerfd y los timers; LLVM libc 22.1.8 no lo define. Se pasa tal cual a
// timerfd_settime/gettime, o sea que su layout ES el de `struct __kernel_itimerspec` (linux/time_types.h), y es una
// copia porque el nombre y los miembros son los de POSIX: `struct itimerspec` con el `struct timespec` de LLVM libc
// (no el __kernel_timespec). <linux/time.h>, que define su propio `struct itimerspec`, choca con el timespec de LLVM
// libc. libc/tests/uapi_copias.def compara sizeof, alignof y offsetof con los del kernel, en un TU aparte.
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

// La zona horaria: src/tz.c. LLVM libc no tiene ninguna de estas, y su localtime da siempre UTC.
extern char *tzname[2];
extern long timezone; // segundos al oeste de UTC, sin horario de verano
extern int daylight;  // 1 si la zona tiene horario de verano
void tzset(void) __NOEXCEPT;
time_t timegm(struct tm *) __NOEXCEPT;

// Como pthread_*: devuelve el código de error, no toca errno.
int clock_nanosleep(clockid_t, int, const struct timespec *, struct timespec *) __NOEXCEPT;

__END_C_DECLS
