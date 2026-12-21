// memfd_create + ftruncate + mmap, sellos con F_ADD_SEALS y F_DUPFD_CLOEXEC.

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
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

int main(void) {
  int fd = memfd_create("midland-test", MFD_CLOEXEC | MFD_ALLOW_SEALING);
  CHECK(fd >= 0);
  CHECK(ftruncate(fd, 4096) == 0);

  char *p = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  CHECK(p != MAP_FAILED);
  strcpy(p, "hola memfd");

  char leido[16] = {};
  CHECK(pread(fd, leido, sizeof leido - 1, 0) == (long)sizeof leido - 1);
  CHECK(strcmp(leido, "hola memfd") == 0);  // la vista mapeada y el fd ven lo mismo

  // Sellos: con SEAL_SHRINK y SEAL_GROW el tamaño queda fijo.
  CHECK(fcntl(fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW) == 0);
  CHECK(fcntl(fd, F_GET_SEALS) == (F_SEAL_SHRINK | F_SEAL_GROW));
  errno = 0;
  CHECK(ftruncate(fd, 8192) == -1 && errno == EPERM);

  // F_DUPFD_CLOEXEC: fd nuevo >= mínimo, con FD_CLOEXEC puesto.
  int d = fcntl(fd, F_DUPFD_CLOEXEC, 100);
  CHECK(d >= 100);
  CHECK((fcntl(d, F_GETFD) & FD_CLOEXEC) != 0);
  CHECK(fcntl(fd, F_GET_SEALS) == fcntl(d, F_GET_SEALS));

  // Sin MFD_ALLOW_SEALING no se puede sellar.
  int s = memfd_create("sin-sellos", MFD_CLOEXEC);
  CHECK(s >= 0);
  errno = 0;
  CHECK(fcntl(s, F_ADD_SEALS, F_SEAL_WRITE) == -1 && errno == EPERM);

  errno = 0;
  CHECK(memfd_create("x", 0xFFFF0000u) == -1 && errno == EINVAL);
  munmap(p, 4096);
  close(fd);
  close(d);
  close(s);
  puts("ok");
  return 0;
}
