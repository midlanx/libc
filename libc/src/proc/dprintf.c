// dprintf y vdprintf. LLVM libc 22.1.8 no las tiene.
//
// Se formatea con vsnprintf en un buffer de la pila (512 bytes) y, si la salida es más larga, en
// uno de malloc del tamaño justo; después un loop de write que sigue ante escrituras parciales y
// EINTR. Devuelve los bytes de la salida formateada, o -1 con errno si formatear o escribir
// falla (si falla a mitad de camino, parte de la salida pudo haber salido, como en glibc).
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int vdprintf(int fd, const char *restrict fmt, va_list ap) {
  char stack[512];
  va_list ap2;
  va_copy(ap2, ap);
  int n = vsnprintf(stack, sizeof stack, fmt, ap2);
  va_end(ap2);
  if (n < 0)
    return -1;

  char *buf = stack;
  if ((size_t)n >= sizeof stack) {
    buf = malloc((size_t)n + 1);
    if (buf == nullptr) {
      errno = ENOMEM;
      return -1;
    }
    va_copy(ap2, ap);
    int m = vsnprintf(buf, (size_t)n + 1, fmt, ap2);
    va_end(ap2);
    if (m != n) {
      free(buf);
      errno = EIO;
      return -1;
    }
  }

  int result = n;
  size_t done = 0;
  while (done < (size_t)n) {
    ssize_t w = write(fd, buf + done, (size_t)n - done);
    if (w < 0) {
      if (errno == EINTR)
        continue;
      result = -1;
      break;
    }
    done += (size_t)w;
  }
  if (buf != stack) {
    int saved = errno;
    free(buf);
    errno = saved;
  }
  return result;
}

int dprintf(int fd, const char *restrict fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int r = vdprintf(fd, fmt, ap);
  va_end(ap);
  return r;
}
