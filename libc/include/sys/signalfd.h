// <sys/signalfd.h>: LLVM libc 22.1.8 no lo trae. struct signalfd_siginfo y SFD_* salen del UAPI
// del kernel (<linux/signalfd.h>); signalfd() está en src/kernel/signalfd.c.
#pragma once

#include <fcntl.h>
#include <signal.h>
#include <stdint.h>

// <linux/signalfd.h> incluye <linux/fcntl.h>, que redefine struct flock distinto del de LLVM
// libc (ver include/fcntl.h). Se marca como ya incluido: O_CLOEXEC y O_NONBLOCK vienen de LLVM.
#ifndef _LINUX_FCNTL_H
#define _LINUX_FCNTL_H
#define __MIDLAND_FAKE_LINUX_FCNTL
#endif
#include <linux/signalfd.h>
#ifdef __MIDLAND_FAKE_LINUX_FCNTL
#undef _LINUX_FCNTL_H
#undef __MIDLAND_FAKE_LINUX_FCNTL
#endif

#ifndef __BEGIN_C_DECLS
#include <__llvm-libc-common.h>
#endif

__BEGIN_C_DECLS

int signalfd(int, const sigset_t *, int) __NOEXCEPT;

__END_C_DECLS
