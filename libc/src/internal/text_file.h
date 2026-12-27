// Leer un archivo de texto del sistema (/etc/passwd, /etc/hosts…) línea por línea.
#pragma once

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

enum { MIDLAND_LINE_MAX = 4096 };

// open + fdopen y no fopen("re"): el fopen de LLVM libc 22.1.8 rechaza el modo "e" (close-on-exec) con EINVAL.
static inline FILE *midland_open_text(const char *path) {
  int fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0)
    return nullptr;
  FILE *f = fdopen(fd, "r");
  if (f == nullptr) {
    int err = errno;
    close(fd);
    errno = err;
  }
  return f;
}

// La próxima línea entera, sin el \n. Una más larga que el buffer se descarta: partirla en dos inventaría una línea.
static inline char *midland_next_line(FILE *f, char line[static MIDLAND_LINE_MAX]) {
  bool descartando = false;
  while (fgets(line, MIDLAND_LINE_MAX, f) != nullptr) {
    size_t n = strlen(line);
    bool entera = n > 0 && line[n - 1] == '\n';
    if (!entera && n == MIDLAND_LINE_MAX - 1) {
      descartando = true;
      continue;
    }
    if (descartando) {
      descartando = false;
      continue;
    }
    if (entera)
      line[n - 1] = '\0';
    return line;
  }
  return nullptr;
}

// El próximo campo separado por espacios o tabs, terminado en NUL; nullptr si no hay más. Corta en '#' (comentario).
static inline char *midland_next_word(char **p) {
  char *s = *p + strspn(*p, " \t\r");
  if (*s == '\0' || *s == '#')
    return nullptr;
  char *e = s + strcspn(s, " \t\r#");
  if (*e == '#')
    *e = '\0';
  else if (*e != '\0')
    *e++ = '\0';
  *p = e;
  return s;
}
