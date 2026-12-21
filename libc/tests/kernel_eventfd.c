// eventfd: contador de ida y vuelta, EFD_NONBLOCK, EFD_SEMAPHORE y error en fd inválido.

#include <errno.h>
#include <stdio.h>

#define CHECK(cond)                                                    \
  do {                                                                 \
    if (!(cond)) {                                                     \
      printf("FALLA %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
      return 1;                                                        \
    }                                                                  \
  } while (0)

#include <sys/eventfd.h>
#include <unistd.h>

int main(void) {
  int fd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
  CHECK(fd >= 0);

  eventfd_t v = 0;
  errno = 0;
  CHECK(eventfd_read(fd, &v) == -1 && errno == EAGAIN);  // contador en 0

  CHECK(eventfd_write(fd, 40) == 0);
  CHECK(eventfd_write(fd, 2) == 0);
  CHECK(eventfd_read(fd, &v) == 0 && v == 42);  // suma y se vacía
  errno = 0;
  CHECK(eventfd_read(fd, &v) == -1 && errno == EAGAIN);
  close(fd);

  // Semáforo: cada lectura devuelve 1 y descuenta 1.
  fd = eventfd(2, EFD_SEMAPHORE | EFD_NONBLOCK);
  CHECK(fd >= 0);
  CHECK(eventfd_read(fd, &v) == 0 && v == 1);
  CHECK(eventfd_read(fd, &v) == 0 && v == 1);
  errno = 0;
  CHECK(eventfd_read(fd, &v) == -1 && errno == EAGAIN);
  close(fd);

  errno = 0;
  CHECK(eventfd_write(-1, 1) == -1 && errno == EBADF);
  puts("ok");
  return 0;
}
