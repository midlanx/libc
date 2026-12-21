// flock: dos open file descriptions del mismo archivo entran en conflicto, aunque sean del mismo proceso.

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
#include <sys/file.h>
#include <stdlib.h>
#include <unistd.h>

// /tmp, o $TMPDIR si está definido (los sandboxes no dejan escribir en /tmp).
static const char *tmpdir(void) {
  const char *t = getenv("TMPDIR");
  return t != nullptr && t[0] != 0 ? t : "/tmp";
}

int main(void) {
  char path[256];
  snprintf(path, sizeof path, "%s/midland-flock-%d", tmpdir(), getpid());
  int a = open(path, O_RDWR | O_CREAT | O_TRUNC, 0600);
  int b = open(path, O_RDWR);
  CHECK(a >= 0 && b >= 0);

  CHECK(flock(a, LOCK_EX | LOCK_NB) == 0);
  errno = 0;
  CHECK(flock(b, LOCK_EX | LOCK_NB) == -1 && errno == EWOULDBLOCK);
  errno = 0;
  CHECK(flock(b, LOCK_SH | LOCK_NB) == -1 && errno == EWOULDBLOCK);

  CHECK(flock(a, LOCK_UN) == 0);
  CHECK(flock(b, LOCK_SH | LOCK_NB) == 0);
  CHECK(flock(a, LOCK_SH | LOCK_NB) == 0);  // los compartidos conviven
  errno = 0;
  CHECK(flock(a, LOCK_EX | LOCK_NB) == -1 && errno == EWOULDBLOCK);

  // Un dup comparte la open file description: no hay conflicto consigo mismo.
  int c = dup(b);
  CHECK(c >= 0 && flock(b, LOCK_UN) == 0 && flock(a, LOCK_UN) == 0);
  CHECK(flock(b, LOCK_EX | LOCK_NB) == 0 && flock(c, LOCK_EX | LOCK_NB) == 0);

  errno = 0;
  CHECK(flock(-1, LOCK_SH) == -1 && errno == EBADF);
  close(a);
  close(b);
  close(c);
  unlink(path);
  puts("ok");
  return 0;
}
