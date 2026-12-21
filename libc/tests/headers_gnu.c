// Overlays de headers con nombres de glibc que pide libdispatch: endian.h (__LITTLE_ENDIAN…),
// errno.h (program_invocation_*), sys/ioctl.h (TIOCOUTQ), pthread.h (sched_yield) y unistd.h
// (_POSIX_THREADS).
#define _GNU_SOURCE
#include <endian.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

int main(void) {
  static_assert(__LITTLE_ENDIAN == 1234 && __BIG_ENDIAN == 4321);
  static_assert(__BYTE_ORDER == __LITTLE_ENDIAN); // x86_64
  static_assert(TIOCOUTQ == 0x5411 && FIONREAD == 0x541B);
  static_assert(_POSIX_THREADS > 0);
  if (sched_yield() != 0) {
    printf("FALLA: sched_yield\n");
    return 1;
  }
  if (program_invocation_short_name == nullptr ||
      strcmp(program_invocation_short_name, "headers_gnu") != 0) {
    printf("FALLA: program_invocation_short_name = \"%s\"\n",
           program_invocation_short_name ? program_invocation_short_name : "(null)");
    return 1;
  }
  printf("headers_gnu: endian, program_invocation_short_name, TIOCOUTQ y sched_yield ok\n");
  return 0;
}
