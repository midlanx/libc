// realpath. LLVM libc 22.1.8 no la trae.
//
// Estrategia: abrir la ruta con O_PATH (el kernel resuelve todos los symlinks, "." y "..") y
// pedir a /proc/self/fd/N su ruta canónica con readlink. Es una sola resolución del lado del
// kernel, sin la carrera TOCTOU de resolver componente por componente en userspace.
//
// DEPENDENCIA: requiere /proc montado. Sin /proc, readlink falla con ENOENT y realpath devuelve
// nullptr con ese errno aunque la ruta exista. Los caminos de /proc/self/fd también cambian con
// un archivo borrado ("... (deleted)"): ese sufijo se devuelve tal cual, como hace glibc cuando
// resuelve por /proc.

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

// Escribe "/proc/self/fd/<fd>" en out (>= 32 bytes).
static void fd_path(char *out, int fd) {
  static const char prefix[] = "/proc/self/fd/";
  memcpy(out, prefix, sizeof prefix - 1);
  char *p = out + sizeof prefix - 1;
  char digits[12];
  int n = 0;
  unsigned v = (unsigned)fd;
  do {
    digits[n++] = (char)('0' + v % 10);
    v /= 10;
  } while (v != 0);
  while (n > 0)
    *p++ = digits[--n];
  *p = '\0';
}

char *realpath(const char *__restrict path, char *__restrict resolved) {
  if (path == nullptr) {
    errno = EINVAL;
    return nullptr;
  }
  if (path[0] == '\0') {
    errno = ENOENT;
    return nullptr;
  }
  int fd = open(path, O_PATH | O_CLOEXEC);
  if (fd < 0)
    return nullptr;

  char link[32];
  fd_path(link, fd);
  char buf[PATH_MAX];
  ssize_t len = readlink(link, buf, sizeof buf);
  int saved = errno;
  close(fd);
  if (len < 0) {
    errno = saved;
    return nullptr;
  }
  if (len >= (ssize_t)sizeof buf) {
    errno = ENAMETOOLONG;
    return nullptr;
  }
  buf[len] = '\0';

  // resolved == nullptr: lo asigna la función (POSIX.1-2008). Si no, se asume PATH_MAX bytes.
  char *out = resolved != nullptr ? resolved : malloc((size_t)len + 1);
  if (out == nullptr) {
    errno = ENOMEM;
    return nullptr;
  }
  memcpy(out, buf, (size_t)len + 1);
  return out;
}
