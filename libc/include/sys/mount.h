// <sys/mount.h>: LLVM libc 22.1.8 no lo trae. Los MS_* salen del UAPI (<linux/mount.h>). MNT_FORCE, MNT_DETACH,
// MNT_EXPIRE y UMOUNT_NOFOLLOW NO tienen header UAPI (están en include/linux/fs.h del kernel, que no se instala):
// quedan como copia, con los valores del kernel, y libc/tests/uapi_fuente.c los compara contra el fuente del kernel
// fijado (falla si cambian; sale con 77 si no hay árbol del kernel). mount/umount/umount2 están en
// src/kernel/mount.c.
#pragma once

#include <linux/mount.h>

#ifndef MNT_FORCE
#define MNT_FORCE 0x00000001
#define MNT_DETACH 0x00000002
#define MNT_EXPIRE 0x00000004
#define UMOUNT_NOFOLLOW 0x00000008
#endif

#ifndef __BEGIN_C_DECLS
#include <__llvm-libc-common.h>
#endif

__BEGIN_C_DECLS

int mount(const char *source, const char *target, const char *fstype, unsigned long flags,
          const void *data) __NOEXCEPT;
int umount(const char *target) __NOEXCEPT;
int umount2(const char *target, int flags) __NOEXCEPT;

__END_C_DECLS
