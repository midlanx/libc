// Directorios sobre getdents64: opendir, fdopendir, readdir, rewinddir, closedir y dirfd.
//
// Reemplaza a la de LLVM libc 22.1.8 (sin rewinddir ni fdopendir, con el estado en una clase C++
// privada que no se puede tocar desde afuera). Todas las funciones de directorios tienen que
// salir de acá: mezclar un DIR de LLVM con uno propio es memoria inválida.
//
// El kernel llena el buffer con registros linux_dirent64 { u64 ino; s64 off; u16 reclen;
// u8 type; char name[]; }, que tienen el mismo layout que el struct dirent de LLVM libc: readdir
// devuelve un puntero adentro del buffer, como hacen musl y glibc. Vale hasta la próxima llamada
// a readdir sobre el mismo DIR.
//
// linux_dirent64 NO es UAPI (include/linux/dirent.h del kernel no se instala): no hay header contra el que compararlo.
// Lo que lo verifica es tests/dirent.c, que lee directorios de verdad contra el kernel real, y los static_assert de
// abajo contra el struct dirent de LLVM.

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <threads.h>
#include <unistd.h>

#include "internal/syscall_ret.h"

static_assert(offsetof(struct dirent, d_ino) == 0);
static_assert(offsetof(struct dirent, d_off) == 8);
static_assert(offsetof(struct dirent, d_reclen) == 16);
static_assert(offsetof(struct dirent, d_type) == 18);
static_assert(offsetof(struct dirent, d_name) == 19);

struct DIR {
  int fd;
  size_t pos;   // próximo registro a devolver
  size_t fill;  // bytes válidos en buf
  mtx_t lock;   // cero = libre: readdir sobre un mismo DIR desde dos threads no se corrompe
  alignas(8) char buf[32'768];
};

DIR *fdopendir(int fd) {
  struct stat st;
  if (fstat(fd, &st) < 0)
    return nullptr;
  if (!S_ISDIR(st.st_mode)) {
    errno = ENOTDIR;
    return nullptr;
  }
  DIR *d = calloc(1, sizeof *d);
  if (d == nullptr)
    return nullptr;
  d->fd = fd;
  return d;
}

DIR *opendir(const char *path) {
  int fd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (fd < 0)
    return nullptr;
  DIR *d = fdopendir(fd);
  if (d == nullptr) {
    int err = errno;
    close(fd);
    errno = err;
  }
  return d;
}

struct dirent *readdir(DIR *d) {
  mtx_lock(&d->lock);
  if (d->pos >= d->fill) {
    long n = midland_syscall(SYS_getdents64, d->fd, (long)d->buf, sizeof d->buf, 0, 0, 0);
    if (n <= 0) {  // 0: fin del directorio (errno intacto); <0: error con errno
      mtx_unlock(&d->lock);
      return nullptr;
    }
    d->fill = (size_t)n;
    d->pos = 0;
  }
  struct dirent *ent = (struct dirent *)(d->buf + d->pos);
  d->pos += ent->d_reclen;
  mtx_unlock(&d->lock);
  return ent;
}

void rewinddir(DIR *d) {
  mtx_lock(&d->lock);
  lseek(d->fd, 0, SEEK_SET);
  d->pos = d->fill = 0;
  mtx_unlock(&d->lock);
}

int dirfd(DIR *d) { return d->fd; }

int closedir(DIR *d) {
  int r = close(d->fd);
  free(d);
  return r;
}
