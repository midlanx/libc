// <sys/inotify.h>: LLVM libc 22.1.8 no trae este header. Constantes y struct inotify_event salen
// del UAPI (<linux/inotify.h>); las funciones, de src/kernel/inotify.c.
#pragma once

#include <stdint.h>

#include <linux/inotify.h>

#ifndef __BEGIN_C_DECLS
#include <__llvm-libc-common.h>
#endif

__BEGIN_C_DECLS

int inotify_init(void) __NOEXCEPT;
int inotify_init1(int) __NOEXCEPT;
int inotify_add_watch(int, const char *, uint32_t) __NOEXCEPT;
int inotify_rm_watch(int, int) __NOEXCEPT;

__END_C_DECLS
