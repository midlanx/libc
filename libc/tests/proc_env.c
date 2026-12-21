// getegid y friends, setenv/unsetenv.

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(cond)                                                    \
  do {                                                                 \
    if (!(cond)) {                                                     \
      printf("FALLA %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
      return 1;                                                        \
    }                                                                  \
  } while (0)

int main(void) {
  // Ids: sin setuid en el test, efectivo == real.
  CHECK(getegid() == getgid());
  CHECK(geteuid() == getuid());
  CHECK(getpid() > 0);
  CHECK(getppid() >= 0);

  // setenv crea, respeta overwrite=0 y pisa con overwrite=1.
  CHECK(getenv("MIDLAND_T1") == nullptr);
  CHECK(setenv("MIDLAND_T1", "uno", 0) == 0);
  CHECK(strcmp(getenv("MIDLAND_T1"), "uno") == 0);
  CHECK(setenv("MIDLAND_T1", "dos", 0) == 0);
  CHECK(strcmp(getenv("MIDLAND_T1"), "uno") == 0);
  CHECK(setenv("MIDLAND_T1", "tres", 1) == 0);
  CHECK(strcmp(getenv("MIDLAND_T1"), "tres") == 0);
  CHECK(setenv("MIDLAND_T1", "", 1) == 0);
  CHECK(strcmp(getenv("MIDLAND_T1"), "") == 0);

  // Un prefijo no es el mismo nombre.
  CHECK(setenv("MIDLAND_T", "corto", 1) == 0);
  CHECK(strcmp(getenv("MIDLAND_T"), "corto") == 0);
  CHECK(strcmp(getenv("MIDLAND_T1"), "") == 0);

  // El valor se copia: modificar el original no cambia el entorno.
  char value[8] = "abc";
  CHECK(setenv("MIDLAND_COPY", value, 1) == 0);
  value[0] = 'X';
  CHECK(strcmp(getenv("MIDLAND_COPY"), "abc") == 0);

  // Muchas variables fuerzan crecer el bloque varias veces.
  char name[32];
  char val[32];
  for (int i = 0; i < 500; i++) {
    snprintf(name, sizeof name, "MIDLAND_BULK_%d", i);
    snprintf(val, sizeof val, "v%d", i);
    CHECK(setenv(name, val, 1) == 0);
  }
  for (int i = 0; i < 500; i++) {
    snprintf(name, sizeof name, "MIDLAND_BULK_%d", i);
    snprintf(val, sizeof val, "v%d", i);
    CHECK(strcmp(getenv(name), val) == 0);
  }

  // unsetenv: borra, es idempotente, no toca las demás.
  CHECK(unsetenv("MIDLAND_T1") == 0);
  CHECK(getenv("MIDLAND_T1") == nullptr);
  CHECK(unsetenv("MIDLAND_T1") == 0);
  CHECK(strcmp(getenv("MIDLAND_T"), "corto") == 0);
  CHECK(strcmp(getenv("MIDLAND_BULK_499"), "v499") == 0);
  CHECK(unsetenv("MIDLAND_NO_EXISTE") == 0);

  // Nombres inválidos.
  errno = 0;
  CHECK(setenv("", "x", 1) == -1 && errno == EINVAL);
  errno = 0;
  CHECK(setenv("A=B", "x", 1) == -1 && errno == EINVAL);
  errno = 0;
  CHECK(setenv(nullptr, "x", 1) == -1 && errno == EINVAL);
  errno = 0;
  CHECK(unsetenv("") == -1 && errno == EINVAL);
  errno = 0;
  CHECK(unsetenv("A=B") == -1 && errno == EINVAL);

  // Lo heredado del proceso también se puede borrar: PATH/HOME suelen existir; se fabrica uno
  // para no depender del entorno del runner.
  CHECK(setenv("MIDLAND_LAST", "1", 1) == 0);
  CHECK(unsetenv("MIDLAND_LAST") == 0);
  CHECK(getenv("MIDLAND_LAST") == nullptr);

  printf("proc_env ok\n");
  return 0;
}
