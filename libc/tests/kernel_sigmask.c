// pthread_sigmask: una señal bloqueada queda pendiente y se entrega al desbloquear.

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

static volatile sig_atomic_t llegadas;
static void handler(int) { llegadas++; }

int main(void) {
  struct sigaction sa = {};
  sa.sa_handler = handler;
  CHECK(sigaction(SIGUSR1, &sa, nullptr) == 0);

  sigset_t set, old;
  sigemptyset(&set);
  sigaddset(&set, SIGUSR1);

  errno = 1234;
  CHECK(pthread_sigmask(SIG_BLOCK, &set, &old) == 0);
  CHECK(errno == 1234);
  CHECK(raise(SIGUSR1) == 0);
  CHECK(llegadas == 0);  // bloqueada: no se entrega

  sigset_t actual;
  CHECK(pthread_sigmask(SIG_BLOCK, nullptr, &actual) == 0);  // consulta pura
  CHECK(actual.__signals[0] & (1UL << (SIGUSR1 - 1)));

  CHECK(pthread_sigmask(SIG_SETMASK, &old, nullptr) == 0);
  CHECK(llegadas == 1);  // al desbloquear, la pendiente se entrega

  errno = 1234;
  CHECK(pthread_sigmask(12345, &set, nullptr) == EINVAL);
  CHECK(errno == 1234);
  puts("ok");
  return 0;
}
