// syslog sobre el socket /dev/log: un datagrama AF_UNIX por mensaje, en formato RFC 3164
// simplificado ("<prioridad>ident[pid]: mensaje"), que journald y rsyslog aceptan.
//
// connect() no existe en LLVM libc 22.1.8: se usa la syscall cruda.

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <syslog.h>
#include <threads.h>
#include <unistd.h>

#include "internal/syscall_ret.h"

static mtx_t lock;  // cero = libre
static int log_fd = -1;
static const char *log_ident = "midland";
static int log_options;
static int log_facility = LOG_USER;
static int log_mask = 0xff;

// Abre y conecta el socket. Con el lock tomado.
static void connect_log(void) {
  if (log_fd >= 0)
    return;
  int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (fd < 0)
    return;
  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  strcpy(addr.sun_path, "/dev/log");
  if (midland_syscall(SYS_connect, fd, (long)&addr, sizeof addr, 0, 0, 0) < 0) {
    close(fd);
    return;
  }
  log_fd = fd;
}

void openlog(const char *ident, int options, int facility) {
  mtx_lock(&lock);
  if (ident != nullptr)
    log_ident = ident;
  log_options = options;
  if (facility != 0)
    log_facility = facility & LOG_FACMASK;
  if (options & LOG_NDELAY)
    connect_log();
  mtx_unlock(&lock);
}

int setlogmask(int mask) {
  mtx_lock(&lock);
  int old = log_mask;
  if (mask != 0)
    log_mask = mask;
  mtx_unlock(&lock);
  return old;
}

void vsyslog(int priority, const char *fmt, va_list ap) {
  int saved_errno = errno;  // syslog no puede cambiar errno (y %m lo leería)
  mtx_lock(&lock);
  if (!(log_mask & LOG_MASK(priority & LOG_PRIMASK))) {
    mtx_unlock(&lock);
    return;
  }
  if ((priority & LOG_FACMASK) == 0)
    priority |= log_facility;

  char msg[1024];
  int head = (log_options & LOG_PID)
                 ? snprintf(msg, sizeof msg, "<%d>%s[%d]: ", priority, log_ident, (int)getpid())
                 : snprintf(msg, sizeof msg, "<%d>%s: ", priority, log_ident);
  if (head < 0 || (size_t)head >= sizeof msg) {
    mtx_unlock(&lock);
    errno = saved_errno;
    return;
  }
  int body = vsnprintf(msg + head, sizeof msg - (size_t)head, fmt, ap);
  size_t len = body < 0 ? (size_t)head : (size_t)head + (size_t)body;
  if (len >= sizeof msg)
    len = sizeof msg - 1;  // truncado

  connect_log();
  if (log_fd >= 0)
    send(log_fd, msg, len, MSG_NOSIGNAL);
  if (log_options & LOG_PERROR) {
    write(STDERR_FILENO, msg + head, len - (size_t)head);
    write(STDERR_FILENO, "\n", 1);
  }
  mtx_unlock(&lock);
  errno = saved_errno;
}

void syslog(int priority, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsyslog(priority, fmt, ap);
  va_end(ap);
}

void closelog(void) {
  mtx_lock(&lock);
  if (log_fd >= 0)
    close(log_fd);
  log_fd = -1;
  mtx_unlock(&lock);
}
