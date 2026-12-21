// getline y getdelim. LLVM libc 22.1.8 no las trae.

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

enum { INITIAL = 120 };

ssize_t getdelim(char **__restrict lineptr, size_t *__restrict n, int delim, FILE *__restrict f) {
  if (lineptr == nullptr || n == nullptr || f == nullptr) {
    errno = EINVAL;
    return -1;
  }
  if (*lineptr == nullptr || *n == 0) {
    char *fresh = realloc(*lineptr, INITIAL);
    if (fresh == nullptr) {
      errno = ENOMEM;
      return -1;
    }
    *lineptr = fresh;
    *n = INITIAL;
  }

  flockfile(f);
  size_t len = 0;
  ssize_t result = -1;
  for (;;) {
    int c = getc_unlocked(f);
    if (c == EOF) {
      // Sin bytes leídos es EOF (o error de stream): -1. Con bytes, se devuelve lo leído.
      if (len > 0 && !ferror_unlocked(f))
        result = (ssize_t)len;
      break;
    }
    // +2: el byte y el NUL.
    if (len + 2 > *n) {
      if (*n > SIZE_MAX / 2) {
        errno = EOVERFLOW;
        break;
      }
      size_t cap = *n * 2;
      char *bigger = realloc(*lineptr, cap);
      if (bigger == nullptr) {
        errno = ENOMEM;
        break;
      }
      *lineptr = bigger;
      *n = cap;
    }
    if (len >= (size_t)INTPTR_MAX - 1) {
      errno = EOVERFLOW;
      break;
    }
    (*lineptr)[len++] = (char)c;
    if (c == delim) {
      result = (ssize_t)len;
      break;
    }
  }
  if (result >= 0 || len > 0)
    (*lineptr)[len] = '\0';
  else
    (*lineptr)[0] = '\0';
  funlockfile(f);
  return result;
}

ssize_t getline(char **__restrict lineptr, size_t *__restrict n, FILE *__restrict f) {
  return getdelim(lineptr, n, '\n', f);
}
