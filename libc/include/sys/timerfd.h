// <sys/timerfd.h>: LLVM libc 22.1.8 no lo trae. Las constantes TFD_* son las del UAPI (<linux/timerfd.h>), que
// se incluye entero: convive con LLVM libc (ver include/fcntl.h). Las funciones están en src/kernel/timerfd.c.
#pragma once

#include <fcntl.h>
#include <linux/timerfd.h>
#include <time.h>

#ifndef __BEGIN_C_DECLS
#include <__llvm-libc-common.h>
#endif

__BEGIN_C_DECLS

int timerfd_create(int, int) __NOEXCEPT;
int timerfd_settime(int, int, const struct itimerspec *__restrict,
                    struct itimerspec *__restrict) __NOEXCEPT;
int timerfd_gettime(int, struct itimerspec *) __NOEXCEPT;

__END_C_DECLS
