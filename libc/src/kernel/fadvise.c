// posix_fadvise. LLVM libc 22.1.8 no la tiene. Es un consejo al page cache; el kernel puede
// ignorarlo. Como posix_fallocate, devuelve el código de error y no toca errno (POSIX).
#include <fcntl.h>
#include <sys/syscall.h>

#include "arch/x86_64/syscall.h"

int posix_fadvise(int fd, off_t offset, off_t len, int advice) {
  long r = midland_syscall6(SYS_fadvise64, fd, offset, len, advice, 0, 0);
  return (unsigned long)r > -4096UL ? (int)-r : 0;
}
