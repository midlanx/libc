// <sys/eventfd.h>: LLVM libc 22.1.8 no trae este header. Las constantes EFD_* salen del UAPI del
// kernel fijado (<linux/eventfd.h>); las tres funciones se implementan en src/kernel/eventfd.c.
#pragma once

#include <stdint.h>

#include <linux/eventfd.h>

#ifndef __BEGIN_C_DECLS
#include <__llvm-libc-common.h>
#endif

__BEGIN_C_DECLS

typedef uint64_t eventfd_t;

int eventfd(unsigned int, int) __NOEXCEPT;
int eventfd_read(int, eventfd_t *) __NOEXCEPT;
int eventfd_write(int, eventfd_t) __NOEXCEPT;

__END_C_DECLS
