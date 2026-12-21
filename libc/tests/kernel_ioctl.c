// sys/ioctl.h con _IOWR (codificación del kernel) y sys/un.h (struct sockaddr_un y SUN_LEN).

#include <errno.h>
#include <stdio.h>

#define CHECK(cond)                                                    \
  do {                                                                 \
    if (!(cond)) {                                                     \
      printf("FALLA %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
      return 1;                                                        \
    }                                                                  \
  } while (0)

#include <stddef.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/un.h>

struct sync_merge_data {
  char name[32];
  int fd2;
  int fence;
  unsigned int flags;
  unsigned int pad;
};

int main(void) {
  // SYNC_IOC_MERGE de libsync.h: _IOWR('>', 3, struct sync_merge_data) = 0xc0303e03 en x86_64.
  CHECK(_IOWR('>', 3, struct sync_merge_data) == 0xc0303e03UL);
  CHECK(_IOC_DIR(_IOWR('>', 3, struct sync_merge_data)) == (_IOC_READ | _IOC_WRITE));
  CHECK(_IO('T', 1) == 0x5401);

  // ioctl real: FIONREAD sobre un fd que no es un archivo da ENOTTY, no un error de prototipo.
  int n;
  errno = 0;
  CHECK(ioctl(-1, FIONREAD, &n) == -1 && errno == EBADF);

  struct sockaddr_un sa = {};
  sa.sun_family = 1;  // AF_UNIX
  strcpy(sa.sun_path, "/tmp/sock");
  CHECK(SUN_LEN(&sa) == offsetof(struct sockaddr_un, sun_path) + 9);
  CHECK(sizeof sa == 110);
  puts("ok");
  return 0;
}
