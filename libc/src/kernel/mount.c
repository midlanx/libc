// mount, umount y umount2. LLVM libc 22.1.8 no los tiene. Los tres necesitan CAP_SYS_ADMIN: sin
// privilegio el kernel responde EPERM y eso es lo que se ve acá.
#include <sys/mount.h>
#include <sys/syscall.h>

#include "internal/syscall_ret.h"

int mount(const char *source, const char *target, const char *fstype, unsigned long flags,
          const void *data) {
  return (int)midland_syscall(SYS_mount, (long)source, (long)target, (long)fstype, (long)flags,
                              (long)data, 0);
}

int umount2(const char *target, int flags) {
  return (int)midland_syscall(SYS_umount2, (long)target, flags, 0, 0, 0, 0);
}

int umount(const char *target) { return umount2(target, 0); }
