// open_memstream (POSIX.1-2008) sobre fopencookie de LLVM libc.
//
// El buffer es del que llama: *ptr y *sizep se actualizan en cada escritura que llega al
// cookie (o sea, en fflush/fclose, cuando stdio vacía su buffer), y *ptr siempre termina en '\0'.
// *sizep es la posición actual, como pide POSIX. Se puede volver atrás con fseek y sobrescribir.

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct memstream {
  char **ptr;
  size_t *sizep;
  char *buf;
  size_t cap;  // bytes reservados, sin contar el '\0' final
  size_t len;  // bytes escritos (máximo alcanzado)
  size_t pos;  // posición actual
};

static void publish(struct memstream *m) {
  *m->ptr = m->buf;
  *m->sizep = m->pos;
}

static ssize_t ms_write(void *cookie, const char *data, size_t n) {
  struct memstream *m = cookie;
  if (n > SIZE_MAX - 1 - m->pos) {
    errno = EFBIG;
    return -1;
  }
  size_t need = m->pos + n;
  if (need > m->cap) {
    size_t cap = m->cap * 2 > need ? m->cap * 2 : need;
    char *buf = realloc(m->buf, cap + 1);
    if (buf == nullptr)
      return -1;  // realloc ya puso ENOMEM
    m->buf = buf;
    m->cap = cap;
  }
  if (m->pos > m->len)  // fseek más allá del final: el hueco son ceros
    memset(m->buf + m->len, 0, m->pos - m->len);
  memcpy(m->buf + m->pos, data, n);
  m->pos = need;
  if (m->pos > m->len)
    m->len = m->pos;
  m->buf[m->len] = '\0';
  publish(m);
  return (ssize_t)n;
}

static int ms_seek(void *cookie, off_t *offset, int whence) {
  struct memstream *m = cookie;
  off_t base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? (off_t)m->pos : (off_t)m->len;
  if (whence != SEEK_SET && whence != SEEK_CUR && whence != SEEK_END) {
    errno = EINVAL;
    return -1;
  }
  off_t target;
  if (__builtin_add_overflow(base, *offset, &target) || target < 0) {
    errno = EINVAL;
    return -1;
  }
  m->pos = (size_t)target;
  *offset = target;
  publish(m);
  return 0;
}

static int ms_close(void *cookie) {
  // El buffer queda para el que llama; sólo se libera el estado.
  free(cookie);
  return 0;
}

FILE *open_memstream(char **ptr, size_t *sizep) {
  if (ptr == nullptr || sizep == nullptr) {
    errno = EINVAL;
    return nullptr;
  }
  struct memstream *m = calloc(1, sizeof *m);
  char *buf = malloc(1);
  if (m == nullptr || buf == nullptr) {
    free(m);
    free(buf);
    return nullptr;
  }
  buf[0] = '\0';
  *m = (struct memstream){.ptr = ptr, .sizep = sizep, .buf = buf};
  publish(m);

  cookie_io_functions_t io = {.read = nullptr, .write = ms_write, .seek = ms_seek,
                              .close = ms_close};
  FILE *f = fopencookie(m, "w", io);
  if (f == nullptr) {
    free(buf);
    free(m);
  }
  return f;
}
