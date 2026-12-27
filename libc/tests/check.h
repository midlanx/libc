// Lo común de las pruebas que siguen después de una falla: cuentan, y el proceso sale con 1 si hubo alguna.
#pragma once

#include <errno.h>
#include <stdio.h>
#include <string.h>

static int fails;

#define CHECK(c)                                                                        \
  do {                                                                                  \
    errno = 0;                                                                          \
    if (!(c)) {                                                                         \
      printf("FALLA %s:%d: %s (errno %d)\n", __FILE__, __LINE__, #c, errno);            \
      fails++;                                                                          \
    }                                                                                   \
  } while (0)

#define FINISH(name)                                                                    \
  do {                                                                                  \
    if (fails == 0)                                                                     \
      printf(name ": OK\n");                                                            \
    else                                                                                \
      printf(name ": %d fallas\n", fails);                                              \
    return fails != 0;                                                                  \
  } while (0)
