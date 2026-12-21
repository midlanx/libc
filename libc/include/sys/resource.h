
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <sys/resource.h>
#pragma clang diagnostic pop

#ifndef __MIDLAND_ID_T
#define __MIDLAND_ID_T
typedef unsigned int id_t;
#endif

// Valores de Linux (include/uapi/linux/resource.h).
#define PRIO_PROCESS 0
#define PRIO_PGRP 1
#define PRIO_USER 2

__BEGIN_C_DECLS

// getpriority devuelve el nice (-20..19); -1 es válido, así que errno distingue el error.
int getpriority(int, id_t) __NOEXCEPT;
int setpriority(int, id_t, int) __NOEXCEPT;

__END_C_DECLS
