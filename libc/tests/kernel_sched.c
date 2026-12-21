// pthread_setschedparam / pthread_getschedparam: SCHED_BATCH en el thread propio (lo que hace
// Mesa en u_queue.c) y en otro thread por su pthread_t, contra el kernel real.
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#define CHECK(c)                                                                                   \
  do {                                                                                             \
    if (!(c)) {                                                                                    \
      printf("FALLA %s:%d: %s\n", __FILE__, __LINE__, #c);                                         \
      return 1;                                                                                    \
    }                                                                                              \
  } while (0)

static atomic_int stop;
static void *idle(void *) {
  while (!stop) {
  }
  return nullptr;
}

int main(void) {
  struct sched_param sp = {0};
  int pol = -1;
  CHECK(pthread_getschedparam(pthread_self(), &pol, &sp) == 0);
  CHECK(pol == SCHED_OTHER);
  sp.sched_priority = 0;
  CHECK(pthread_setschedparam(pthread_self(), SCHED_BATCH, &sp) == 0);
  CHECK(pthread_getschedparam(pthread_self(), &pol, &sp) == 0 && pol == SCHED_BATCH);

  pthread_t t;
  CHECK(pthread_create(&t, nullptr, idle, nullptr) == 0);
  CHECK(pthread_getschedparam(t, &pol, &sp) == 0);
  printf("el thread nuevo hereda la política: %d (SCHED_BATCH = %d)\n", pol, SCHED_BATCH);
  CHECK(pthread_setschedparam(t, SCHED_OTHER, &sp) == 0);
  CHECK(pthread_getschedparam(t, &pol, &sp) == 0 && pol == SCHED_OTHER);
  // Sin privilegios no se puede subir a tiempo real: el kernel dice EPERM (no éxito).
  sp.sched_priority = 10;
  int r = pthread_setschedparam(t, SCHED_FIFO, &sp);
  CHECK(r == EPERM || r == 0);
  stop = 1;
  CHECK(pthread_join(t, nullptr) == 0);
  printf("kernel_sched: SCHED_BATCH propio y de otro thread; SCHED_FIFO sin privilegios: %s\n",
         r == EPERM ? "EPERM" : "permitido (con privilegios)");
  return 0;
}
