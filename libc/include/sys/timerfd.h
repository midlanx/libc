// <sys/timerfd.h>: LLVM libc 22.1.8 no lo trae. Las constantes TFD_* tienen los valores del UAPI
// (<linux/timerfd.h>); no se incluye ese header porque arrastra <linux/fcntl.h>, que choca con
// el struct flock de LLVM libc. Las funciones están en src/kernel/timerfd.c.
#pragma once

#include <fcntl.h>
#include <time.h>

#define TFD_TIMER_ABSTIME (1 << 0)
#define TFD_TIMER_CANCEL_ON_SET (1 << 1)
#define TFD_CLOEXEC O_CLOEXEC
#define TFD_NONBLOCK O_NONBLOCK

#ifndef __BEGIN_C_DECLS
#include <__llvm-libc-common.h>
#endif

__BEGIN_C_DECLS

int timerfd_create(int, int) __NOEXCEPT;
int timerfd_settime(int, int, const struct itimerspec *__restrict,
                    struct itimerspec *__restrict) __NOEXCEPT;
int timerfd_gettime(int, struct itimerspec *) __NOEXCEPT;

__END_C_DECLS
