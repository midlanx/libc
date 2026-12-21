// getegid. LLVM libc 22.1.8 trae getuid, geteuid, getgid, getpid y getppid, pero no getegid.

#include <unistd.h>

#include <sys/syscall.h>

#include "internal/syscall_ret.h"

gid_t getegid(void) {
  // getegid no puede fallar.
  return (gid_t)midland_syscall(SYS_getegid, 0, 0, 0, 0, 0, 0);
}
