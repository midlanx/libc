// backtrace y backtrace_symbols: las direcciones caen adentro de las funciones que llamaron, en orden. En un hilo, igual.

#include <execinfo.h>
#include <stdint.h>
#include <stdlib.h>
#include <threads.h>

#include "check.h"

static void *frames[64];
static int count;

[[gnu::noinline]] static int inner(void) {
  count = backtrace(frames, 64);
  return count;
}
[[gnu::noinline]] static int middle(void) { return inner() + 1; }
[[gnu::noinline]] static int outer(void) { return middle() + 1; }

// La función de cada marco, por cercanía: son chicas y están juntas.
static bool within(void *ip, int (*f)(void)) {
  uintptr_t a = (uintptr_t)ip, b = (uintptr_t)f;
  return a > b && a - b < 128;
}

[[gnu::noinline]] static int limited(void) {
  void *few[2];
  int none = backtrace(few, 0);
  return backtrace(few, 2) * 10 + none;
}

static int in_thread(void *) { return outer() > 5 && within(frames[0], inner) && within(frames[2], outer); }

int main(void) {
  CHECK(outer() == count + 2 && count >= 4);
  CHECK(within(frames[0], inner) && within(frames[1], middle) && within(frames[2], outer));
  CHECK(!within(frames[0], outer) || !within(frames[2], inner)); // el criterio distingue
  CHECK(limited() == 20);
  char **s = backtrace_symbols(frames, count);
  char want[32];
  snprintf(want, sizeof want, "[0x%lx]", (unsigned long)(uintptr_t)frames[1]);
  CHECK(s != nullptr && strcmp(s[1], want) == 0);
  free(s);
  thrd_t t;
  int ok = 0;
  CHECK(thrd_create(&t, in_thread, nullptr) == thrd_success && thrd_join(t, &ok) == thrd_success && ok == 1);
  FINISH("backtrace");
}
