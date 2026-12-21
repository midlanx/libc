// signalfd: SIGUSR1 bloqueada y leída como siginfo; máscara vacía no recibe nada (EAGAIN).

#include <errno.h>
#include <stdio.h>

#define CHECK(cond)                                                    \
  do {                                                                 \
    if (!(cond)) {                                                     \
      printf("FALLA %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
      return 1;                                                        \
    }                                                                  \
  } while (0)

#include <signal.h>
#include <sys/signalfd.h>
#include <unistd.h>

int main(void) {
  sigset_t m;
  CHECK(sigemptyset(&m) == 0 && sigaddset(&m, SIGUSR1) == 0);
  CHECK(sigprocmask(SIG_BLOCK, &m, nullptr) == 0);
  int fd = signalfd(-1, &m, SFD_NONBLOCK | SFD_CLOEXEC);
  CHECK(fd >= 0);

  struct signalfd_siginfo si;
  errno = 0;
  CHECK(read(fd, &si, sizeof si) == -1 && errno == EAGAIN);

  CHECK(kill(getpid(), SIGUSR1) == 0);
  CHECK(read(fd, &si, sizeof si) == (ssize_t)sizeof si);
  CHECK(sizeof si == 128);
  CHECK(si.ssi_signo == SIGUSR1);
  CHECK(si.ssi_pid == (unsigned)getpid());
  close(fd);

  errno = 0;
  CHECK(signalfd(-1, nullptr, 0) == -1 && errno == EFAULT);
  puts("ok");
  return 0;
}
