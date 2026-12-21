#include <linux/fcntl.h>
#include <linux/limits.h>
#include <asm/socket.h>
#include <linux/timerfd.h>
#include "uapi_includes.h"
#include <stdio.h>

// Lo que sale del kernel tiene el valor del kernel y es el mismo en todos los caminos.
static_assert(TFD_CLOEXEC == O_CLOEXEC && TFD_NONBLOCK == O_NONBLOCK);
static_assert(SOCK_CLOEXEC == O_CLOEXEC && SOCK_NONBLOCK == O_NONBLOCK);
static_assert(PATH_MAX > 0 && NAME_MAX > 0);
static_assert(LOCK_SH != LOCK_EX && LOCK_NB != LOCK_UN);
static_assert(F_DUPFD_CLOEXEC != F_SETPIPE_SZ && F_SEAL_EXEC != 0 && POSIX_FADV_DONTNEED != 0);
static_assert(SOL_SOCKET != 0 && SO_ACCEPTCONN != 0);
static_assert(__USER_HZ > 0);
static_assert(sizeof(struct sysinfo) >= 64);

int main(void) {
  printf("uapi_includes (C): los overlays, LLVM libc y el kernel juntos, sin avisos\n");
  return 0;
}
