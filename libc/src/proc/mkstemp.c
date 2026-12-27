// mkstemp, mkostemp, mkstemps, mkostemps y mktemp. LLVM libc 22.1.8 no las trae.
//
// Los 6 caracteres del sufijo salen de getrandom (no de rand: predecible = vulnerabilidad de
// symlink/precomputación en /tmp). El archivo se crea con O_EXCL y modo 0600; si ya existe
// (EEXIST) se reintenta con otro sufijo.

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>

#include <sys/random.h>
#include <sys/stat.h>

enum { SUFFIX_LEN = 6, MAX_TRIES = 100 };

static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";

// Rellena `out` con n caracteres del alfabeto. Muestreo por rechazo: 62 no divide 256, y
// módulo directo sesgaría los primeros 8 símbolos.
static bool random_chars(char *out, size_t n) {
  size_t filled = 0;
  while (filled < n) {
    unsigned char bytes[16];
    ssize_t got = getrandom(bytes, sizeof bytes, 0);
    if (got < 0) {
      if (errno == EINTR)
        continue;
      return false;
    }
    for (ssize_t i = 0; i < got && filled < n; i++)
      if (bytes[i] < 248)  // 248 = 62 * 4
        out[filled++] = alphabet[bytes[i] % 62];
  }
  return true;
}

// La general: las XXXXXX van seguidas de `suffixlen` caracteres fijos (ej. ".txt").
int mkostemps(char *template, int suffixlen, int flags) {
  size_t len = template != nullptr ? strlen(template) : 0;
  if (suffixlen < 0 || len < SUFFIX_LEN + (size_t)suffixlen ||
      memcmp(template + len - (size_t)suffixlen - SUFFIX_LEN, "XXXXXX", SUFFIX_LEN) != 0) {
    errno = EINVAL;
    return -1;
  }
  char *suffix = template + len - (size_t)suffixlen - SUFFIX_LEN;
  for (int tries = 0; tries < MAX_TRIES; tries++) {
    if (!random_chars(suffix, SUFFIX_LEN))
      break;
    int fd = open(template, O_RDWR | O_CREAT | O_EXCL | flags, 0600);
    if (fd >= 0)
      return fd;
    if (errno != EEXIST)
      break;
  }
  // El contrato de POSIX deja el template indefinido al fallar; glibc lo restaura a XXXXXX.
  memcpy(suffix, "XXXXXX", SUFFIX_LEN);
  return -1;
}

int mkostemp(char *template, int flags) { return mkostemps(template, 0, flags); }
int mkstemps(char *template, int suffixlen) { return mkostemps(template, suffixlen, 0); }
int mkstemp(char *template) { return mkostemps(template, 0, 0); }

char *mktemp(char *template) {
  size_t len = strlen(template);
  if (len < SUFFIX_LEN || memcmp(template + len - SUFFIX_LEN, "XXXXXX", SUFFIX_LEN) != 0) {
    errno = EINVAL;
    *template = '\0';
    return template;
  }
  int saved = errno;
  for (int tries = 0; tries < MAX_TRIES; tries++) {
    struct stat st;
    if (!random_chars(template + len - SUFFIX_LEN, SUFFIX_LEN))
      break;
    if (lstat(template, &st) == 0) {
      errno = EEXIST;
      continue;
    }
    if (errno != ENOENT)
      break; // el directorio no existe o no se puede mirar
    errno = saved;
    return template;
  }
  *template = '\0';
  return template;
}
