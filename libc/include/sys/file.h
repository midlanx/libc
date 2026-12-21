// <sys/file.h>: LLVM libc 22.1.8 no trae este header. flock se implementa en src/kernel/flock.c.
#pragma once

#include <fcntl.h>

#ifndef __BEGIN_C_DECLS
#include <__llvm-libc-common.h>
#endif

// Los valores de LOCK_* no están en ningún header UAPI: son los del ABI histórico de flock(2)
// (fs/locks.c: LOCK_SH=1, LOCK_EX=2, LOCK_NB=4, LOCK_UN=8). El kernel los exige tal cual.
#define LOCK_SH 1
#define LOCK_EX 2
#define LOCK_NB 4
#define LOCK_UN 8

__BEGIN_C_DECLS

int flock(int, int) __NOEXCEPT;

__END_C_DECLS
