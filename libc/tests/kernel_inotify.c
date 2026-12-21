// inotify: un archivo creado en un directorio vigilado entrega IN_CREATE con su nombre.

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
#include <sys/inotify.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <unistd.h>

// /tmp, o $TMPDIR si está definido (los sandboxes no dejan escribir en /tmp).
static const char *tmpdir(void) {
  const char *t = getenv("TMPDIR");
  return t != nullptr && t[0] != 0 ? t : "/tmp";
}

int main(void) {
  char dir[256], file[300];
  snprintf(dir, sizeof dir, "%s/midland-inotify-%d", tmpdir(), getpid());
  snprintf(file, sizeof file, "%s/nuevo.txt", dir);
  CHECK(mkdir(dir, 0700) == 0);

  int in = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
  CHECK(in >= 0);
  int wd = inotify_add_watch(in, dir, IN_CREATE | IN_DELETE);
  CHECK(wd >= 0);

  alignas(struct inotify_event) char buf[512];
  errno = 0;
  CHECK(read(in, buf, sizeof buf) == -1 && errno == EAGAIN);  // nada todavía

  int fd = open(file, O_WRONLY | O_CREAT, 0600);
  CHECK(fd >= 0);
  close(fd);

  long n = read(in, buf, sizeof buf);
  CHECK(n >= (long)sizeof(struct inotify_event));
  const struct inotify_event *ev = (const struct inotify_event *)buf;
  CHECK(ev->wd == wd && (ev->mask & IN_CREATE) && strcmp(ev->name, "nuevo.txt") == 0);

  unlink(file);
  n = read(in, buf, sizeof buf);
  CHECK(n > 0 && (((const struct inotify_event *)buf)->mask & IN_DELETE));

  CHECK(inotify_rm_watch(in, wd) == 0);
  errno = 0;
  CHECK(inotify_rm_watch(in, wd) == -1 && errno == EINVAL);  // ya no existe
  errno = 0;
  CHECK(inotify_add_watch(in, "/no/existe/midland", IN_CREATE) == -1 && errno == ENOENT);
  close(in);
  rmdir(dir);
  puts("ok");
  return 0;
}
