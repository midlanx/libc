// random/srandom, alloca, posix_memalign, limits y strcasecmp (declarada, ya en LLVM libc).

#include <alloca.h>
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define CHECK(cond)                                                    \
  do {                                                                 \
    if (!(cond)) {                                                     \
      printf("FALLA %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
      return 1;                                                        \
    }                                                                  \
  } while (0)

static int fill_alloca(int n) {
  char *p = alloca((size_t)n);
  memset(p, 7, (size_t)n);
  int sum = 0;
  for (int i = 0; i < n; i++)
    sum += p[i];
  return sum;
}

int main(void) {
  // random sin srandom previo: semilla 1; las primeras salidas de glibc con srandom(1).
  CHECK(random() == 1804289383L);
  CHECK(random() == 846930886L);
  CHECK(random() == 1681692777L);
  // Reiniciar la semilla reinicia la secuencia.
  srandom(1);
  CHECK(random() == 1804289383L);
  srandom(42);
  long a = random();
  srandom(42);
  CHECK(random() == a);
  srandom(43);
  CHECK(random() != a);
  // Rango [0, 2^31).
  srandom(7);
  long max = 0;
  for (int i = 0; i < 10000; i++) {
    long r = random();
    CHECK(r >= 0 && r <= 2147483647L);
    if (r > max)
      max = r;
  }
  CHECK(max > 1'000'000'000L);

  // alloca (a través de stdlib.h también).
  CHECK(fill_alloca(100) == 700);

  // posix_memalign.
  void *p = nullptr;
  CHECK(posix_memalign(&p, 64, 1000) == 0);
  CHECK(p != nullptr && ((uintptr_t)p % 64) == 0);
  free(p);
  CHECK(posix_memalign(&p, 3, 100) == EINVAL);

  CHECK(PATH_MAX == 4096);
  char path[PATH_MAX];
  CHECK(sizeof path == 4096);

  CHECK(strcasecmp("Hola", "hOLA") == 0);
  CHECK(strcasecmp("a", "b") < 0);
  CHECK(strncasecmp("HolaX", "holaY", 4) == 0);
  CHECK(strncasecmp("HolaX", "holaY", 5) != 0);

  printf("proc_misc ok\n");
  return 0;
}
