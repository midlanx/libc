// posix_fallocate: agranda el archivo, devuelve el código de error y no toca errno.

#include <errno.h>
#include <stdio.h>

#define CHECK(cond)                                                    \
  do {                                                                 \
    if (!(cond)) {                                                     \
      printf("FALLA %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
      return 1;                                                        \
    }                                                                  \
  } while (0)

#include <fcntl.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <unistd.h>

// /tmp, o $TMPDIR si está definido (los sandboxes no dejan escribir en /tmp).
static const char *tmpdir(void) {
  const char *t = getenv("TMPDIR");
  return t != nullptr && t[0] != 0 ? t : "/tmp";
}

int main(void) {
  char path[256];
  snprintf(path, sizeof path, "%s/midland-falloc-%d", tmpdir(), getpid());
  int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0600);
  CHECK(fd >= 0);

  struct stat st;
  CHECK(fstat(fd, &st) == 0 && st.st_size == 0);

  errno = 1234;
  CHECK(posix_fallocate(fd, 0, 1 << 20) == 0);
  CHECK(errno == 1234);  // éxito: errno intacto
  CHECK(fstat(fd, &st) == 0 && st.st_size == 1 << 20);
  CHECK(st.st_blocks > 0);  // reservó bloques de verdad

  CHECK(posix_fallocate(fd, 1 << 20, 4096) == 0);  // sigue creciendo
  CHECK(fstat(fd, &st) == 0 && st.st_size == (1 << 20) + 4096);

  errno = 1234;
  CHECK(posix_fallocate(-1, 0, 10) == EBADF);
  CHECK(posix_fallocate(fd, 0, 0) == EINVAL);
  CHECK(posix_fallocate(fd, -1, 10) == EINVAL);
  CHECK(errno == 1234);  // los errores se devuelven, no se escriben en errno

  close(fd);
  unlink(path);
  puts("ok");
  return 0;
}
