// <sys/signalfd.h>: LLVM libc 22.1.8 no lo trae. struct signalfd_siginfo y SFD_* salen del UAPI
// del kernel (<linux/signalfd.h>); signalfd() está en src/kernel/signalfd.c.
#pragma once

#include <fcntl.h>
#include <signal.h>
#include <stdint.h>

// Lleva <linux/fcntl.h>, que convive con el de LLVM libc (ver include/fcntl.h).
#include <linux/signalfd.h>

#ifndef __BEGIN_C_DECLS
#include <__llvm-libc-common.h>
#endif

__BEGIN_C_DECLS

int signalfd(int, const sigset_t *, int) __NOEXCEPT;

__END_C_DECLS
