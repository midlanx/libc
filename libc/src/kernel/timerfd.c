// timerfd_create/settime/gettime. LLVM libc 22.1.8 no los tiene.
#include <sys/syscall.h>
#include <sys/timerfd.h>

#include "internal/syscall_ret.h"

static_assert(sizeof(struct itimerspec) == 32, "itimerspec distinto del del kernel");

int timerfd_create(int clockid, int flags) {
  return (int)midland_syscall(SYS_timerfd_create, clockid, flags, 0, 0, 0, 0);
}

int timerfd_settime(int fd, int flags, const struct itimerspec *restrict new_value,
                    struct itimerspec *restrict old_value) {
  return (int)midland_syscall(SYS_timerfd_settime, fd, flags, (long)new_value, (long)old_value, 0,
                              0);
}

int timerfd_gettime(int fd, struct itimerspec *curr_value) {
  return (int)midland_syscall(SYS_timerfd_gettime, fd, (long)curr_value, 0, 0, 0, 0);
}
