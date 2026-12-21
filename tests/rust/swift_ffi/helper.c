// Lo que la prueba del FFI le pide a C (midland_ffi.h): salida sin stdio, el reloj y exit.
#include "midland_ffi.h"
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

void midland_say(const char *s) {
  size_t n = strlen(s);
  while (n) { ssize_t w = write(1, s, n); if (w <= 0) return; s += w; n -= (size_t)w; }
  (void)!write(1, "\n", 1);
}

unsigned long long midland_now_ns(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (unsigned long long)t.tv_sec * 1000000000ull + (unsigned long long)t.tv_nsec;
}

_Noreturn void midland_exit(int code) { exit(code); }
