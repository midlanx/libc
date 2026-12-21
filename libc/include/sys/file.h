// <sys/file.h>: LLVM libc 22.1.8 no trae este header. flock se implementa en src/kernel/flock.c.
#pragma once

#include <fcntl.h>

#ifndef __BEGIN_C_DECLS
#include <__llvm-libc-common.h>
#endif

// LOCK_SH, LOCK_EX, LOCK_NB y LOCK_UN son del UAPI (asm-generic/fcntl.h), que <linux/fcntl.h> incluye: nada
// de copias a mano.
#include <linux/fcntl.h>

__BEGIN_C_DECLS

int flock(int, int) __NOEXCEPT;

__END_C_DECLS
