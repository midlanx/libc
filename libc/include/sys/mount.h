// <sys/mount.h>: LLVM libc 22.1.8 no lo trae. Los MS_* salen del UAPI (<linux/mount.h>); MNT_* y
// UMOUNT_NOFOLLOW no están en ese header (son de <linux/fs.h>/ABI de umount2), se definen acá con
// los valores del kernel. mount/umount/umount2 están en src/kernel/mount.c.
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
