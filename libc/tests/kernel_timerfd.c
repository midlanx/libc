// timerfd: one-shot relativo de 20 ms, lectura de expiraciones y timerfd_gettime.

#include <errno.h>
#include <stdint.h>
#include <stdio.h>

#define CHECK(cond)                                                    \
  do {                                                                 \
    if (!(cond)) {                                                     \
      printf("FALLA %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
      return 1;                                                        \
    }                                                                  \
  } while (0)

#include <sys/timerfd.h>
#include <time.h>
#include <unistd.h>

int main(void) {
  int fd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC);
  CHECK(fd >= 0);
  struct itimerspec its = {.it_value = {.tv_sec = 0, .tv_nsec = 20'000'000L}};
  CHECK(timerfd_settime(fd, 0, &its, nullptr) == 0);

  struct itimerspec cur;
  CHECK(timerfd_gettime(fd, &cur) == 0);
  CHECK(cur.it_value.tv_sec == 0 && cur.it_value.tv_nsec > 0 && cur.it_value.tv_nsec <= 20'000'000L);
  CHECK(cur.it_interval.tv_sec == 0 && cur.it_interval.tv_nsec == 0);

  // read bloquea hasta que vence y devuelve la cantidad de expiraciones.
  uint64_t n = 0;
  CHECK(read(fd, &n, sizeof n) == (ssize_t)sizeof n);
  CHECK(n == 1);

  // One-shot ya disparado: gettime devuelve 0 y ya no hay nada que leer.
  CHECK(timerfd_gettime(fd, &cur) == 0);
  CHECK(cur.it_value.tv_sec == 0 && cur.it_value.tv_nsec == 0);
  close(fd);

  // Periódico + TFD_NONBLOCK: sin vencer todavía da EAGAIN; el old_value devuelve el anterior.
  fd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK);
  CHECK(fd >= 0);
  struct itimerspec per = {.it_interval = {.tv_nsec = 10'000'000L},
                           .it_value = {.tv_sec = 100}};
  CHECK(timerfd_settime(fd, 0, &per, nullptr) == 0);
  errno = 0;
  CHECK(read(fd, &n, sizeof n) == -1 && errno == EAGAIN);
  struct itimerspec old;
  CHECK(timerfd_settime(fd, 0, &its, &old) == 0);
  CHECK(old.it_interval.tv_nsec == 10'000'000L);
  close(fd);

  errno = 0;
  CHECK(timerfd_create(-1, 0) == -1 && errno == EINVAL);
  puts("ok");
  return 0;
}
