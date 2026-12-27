// setenv y unsetenv. LLVM libc 22.1.8 trae getenv (lee `environ`) pero no puede modificarlo.
//
// HALLAZGO: el getenv de LLVM libc NO lee `environ`: lee una copia interna (`app.env_ptr`)
// fijada en el arranque. Con esa getenv, un setenv posterior sería invisible. Por eso este
// archivo también define getenv, sobre `environ`; el enlazador la prefiere a la de libc.a
// (getenv.o de LLVM no define ningún otro símbolo, así que ese miembro no se enlaza).
//
// El bloque inicial de `environ` apunta a la pila del proceso (lo arma el kernel) y no se puede
// crecer; en la primera modificación se copia a un arreglo propio en el heap. Si el programa
// reasigna `environ` por su cuenta, se detecta (environ != nuestro bloque) y se vuelve a copiar.
//
// Los strings "NOMBRE=valor" reemplazados o removidos NO se liberan: un getenv previo pudo
// devolver un puntero a ellos y el contrato de POSIX permite que siga vivo. Es la misma fuga
// acotada que tiene glibc en la práctica. Un lock de spin protege la tabla (las secciones son
// de pocos microsegundos); getenv de LLVM no toma lock, igual que en glibc.

#include <errno.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>

extern char **environ;

static atomic_flag lock = ATOMIC_FLAG_INIT;
static char **block;       // el arreglo que creamos nosotros
static size_t block_cap;   // capacidad en punteros, contando el nullptr final

static void lock_acquire(void) {
  while (atomic_flag_test_and_set_explicit(&lock, memory_order_acquire)) {
  }
}

static void lock_release(void) { atomic_flag_clear_explicit(&lock, memory_order_release); }

static bool valid_name(const char *name) {
  return name != nullptr && name[0] != '\0' && strchr(name, '=') == nullptr;
}

static size_t env_count(void) {
  size_t n = 0;
  if (environ != nullptr)
    while (environ[n] != nullptr)
      n++;
  return n;
}

// Garantiza que `environ` sea nuestro bloque con lugar para `extra` entradas más. Devuelve false
// con errno = ENOMEM si no hay memoria.
static bool own_block(size_t extra) {
  size_t n = env_count();
  if (environ == block && block != nullptr && n + extra + 1 <= block_cap)
    return true;
  size_t cap = (n + extra + 1) * 2;
  char **fresh = malloc(cap * sizeof *fresh);
  if (fresh == nullptr) {
    errno = ENOMEM;
    return false;
  }
  for (size_t i = 0; i < n; i++)
    fresh[i] = environ[i];
  fresh[n] = nullptr;
  // El bloque anterior sólo se libera si era nuestro y nadie lo reemplazó.
  if (environ == block)
    free(block);
  block = fresh;
  block_cap = cap;
  environ = fresh;
  return true;
}

// Índice de `name` en environ, o env_count() si no está.
static size_t find(const char *name, size_t len) {
  size_t i = 0;
  if (environ != nullptr)
    for (; environ[i] != nullptr; i++)
      if (strncmp(environ[i], name, len) == 0 && environ[i][len] == '=')
        return i;
  return i;
}

char *getenv(const char *name) {
  if (name == nullptr || name[0] == '\0' || environ == nullptr)
    return nullptr;
  size_t nlen = strlen(name);
  size_t at = find(name, nlen);
  return environ[at] != nullptr ? environ[at] + nlen + 1 : nullptr;
}

int setenv(const char *name, const char *value, int overwrite) {
  if (!valid_name(name) || value == nullptr) {
    errno = EINVAL;
    return -1;
  }
  size_t nlen = strlen(name);
  size_t vlen = strlen(value);
  char *entry = malloc(nlen + 1 + vlen + 1);
  if (entry == nullptr) {
    errno = ENOMEM;
    return -1;
  }
  memcpy(entry, name, nlen);
  entry[nlen] = '=';
  memcpy(entry + nlen + 1, value, vlen + 1);

  lock_acquire();
  size_t at = find(name, nlen);
  bool exists = environ != nullptr && environ[at] != nullptr;
  if (exists && !overwrite) {
    lock_release();
    free(entry);
    return 0;
  }
  if (!own_block(exists ? 0 : 1)) {
    lock_release();
    free(entry);
    return -1;
  }
  // own_block pudo mover environ: el índice sigue valiendo (se copia en orden).
  if (!exists) {
    environ[at + 1] = nullptr;
  }
  environ[at] = entry;
  lock_release();
  return 0;
}

int unsetenv(const char *name) {
  if (!valid_name(name)) {
    errno = EINVAL;
    return -1;
  }
  size_t nlen = strlen(name);
  lock_acquire();
  // Se compactan todas las ocurrencias (un environ heredado puede traer duplicados).
  if (environ != nullptr) {
    size_t out = 0;
    for (size_t i = 0; environ[i] != nullptr; i++) {
      if (strncmp(environ[i], name, nlen) == 0 && environ[i][nlen] == '=')
        continue;
      environ[out++] = environ[i];
    }
    environ[out] = nullptr;
  }
  lock_release();
  return 0;
}

// El kernel pone AT_SECURE cuando el programa ganó privilegios al ejecutarse: su entorno es de otro usuario.
char *secure_getenv(const char *name) { return getauxval(AT_SECURE) != 0 ? nullptr : getenv(name); }
