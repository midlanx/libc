// ppoll, secure_getenv, getdtablesize y pthread_attr_setscope. backtrace: backtrace.c.

#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

#include "check.h"

static volatile sig_atomic_t hits;
static void handler(int) { hits++; }

int main(void) {
  int fds[2];
  CHECK(pipe(fds) == 0);
  struct pollfd p = {.fd = fds[0], .events = POLLIN};
  struct timespec wait = {.tv_nsec = 20'000'000}, a, b;
  clock_gettime(CLOCK_MONOTONIC, &a);
  CHECK(ppoll(&p, 1, &wait, nullptr) == 0);
  clock_gettime(CLOCK_MONOTONIC, &b);
  CHECK((b.tv_sec - a.tv_sec) * 1'000'000'000 + b.tv_nsec - a.tv_nsec >= 20'000'000);
  CHECK(wait.tv_sec == 0 && wait.tv_nsec == 20'000'000); // la syscall lo pisa; la función no
  CHECK(write(fds[1], "x", 1) == 1 && ppoll(&p, 1, nullptr, nullptr) == 1 && p.revents == POLLIN);
  // La máscara vale sólo mientras espera: una señal bloqueada y pendiente entra ahí.
  sigset_t block, none;
  sigemptyset(&none);
  sigemptyset(&block);
  sigaddset(&block, SIGUSR1);
  sigaction(SIGUSR1, &(struct sigaction){.sa_handler = handler}, nullptr);
  sigprocmask(SIG_BLOCK, &block, nullptr);
  raise(SIGUSR1);
  CHECK(hits == 0);
  CHECK(ppoll(nullptr, 0, &(struct timespec){.tv_sec = 5}, &none) == -1 && errno == EINTR && hits == 1);

  // En un programa setuid daría nullptr; acá no lo es.
  setenv("MIDLAND_X", "1", 1);
  CHECK(secure_getenv("MIDLAND_X") != nullptr && secure_getenv("MIDLAND_NO") == nullptr);

  struct rlimit rl;
  CHECK(getrlimit(RLIMIT_NOFILE, &rl) == 0 && getdtablesize() == (int)rl.rlim_cur);
  rl.rlim_cur = 100;
  CHECK(setrlimit(RLIMIT_NOFILE, &rl) == 0 && getdtablesize() == 100);

  pthread_attr_t attr;
  pthread_attr_init(&attr);
  CHECK(pthread_attr_setscope(&attr, PTHREAD_SCOPE_SYSTEM) == 0);
  CHECK(pthread_attr_setscope(&attr, PTHREAD_SCOPE_PROCESS) == ENOTSUP && pthread_attr_setscope(&attr, 9) == EINVAL);
  FINISH("misc_extra");
}
