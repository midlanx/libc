
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <sys/resource.h>
#pragma clang diagnostic pop

#ifndef __MIDLAND_ID_T
#define __MIDLAND_ID_T
typedef unsigned int id_t;
#endif

// Copia de PRIO_* de <linux/resource.h>, que no se puede incluir: redefine struct rlimit (el de LLVM libc, medido:
// "redefinition of 'rlimit'"). libc/tests/uapi_copias.c la compara con el header del kernel en un TU aparte.
#define PRIO_PROCESS 0
#define PRIO_PGRP 1
#define PRIO_USER 2

__BEGIN_C_DECLS

// getpriority devuelve el nice (-20..19); -1 es válido, así que errno distingue el error.
int getpriority(int, id_t) __NOEXCEPT;
int setpriority(int, id_t, int) __NOEXCEPT;

__END_C_DECLS
