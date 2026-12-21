// rewind, mknod (FIFO), mkfifo/mkfifoat, utime, mkstemps, y un socket AF_UNIX con bind/listen/connect/accept.

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <utime.h>

#define CHECK(cond)                                                    \
  do {                                                                 \
    if (!(cond)) {                                                     \
      printf("FALLA %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
      return 1;                                                        \
    }                                                                  \
  } while (0)

int main(void) {
  const char *tmp = getenv("TMPDIR");
  if (tmp == nullptr)
    tmp = "/tmp";
  char path[512];

  // mkstemps: las XXXXXX van antes del sufijo fijo.
  snprintf(path, sizeof path, "%s/midland-XXXXXX.log", tmp);
  int fd = mkstemps(path, 4);
  CHECK(fd >= 0);
  CHECK(strcmp(path + strlen(path) - 4, ".log") == 0);
  CHECK(strstr(path, "XXXXXX") == nullptr);

  // rewind: vuelve al principio y limpia el error/EOF.
  FILE *f = fdopen(fd, "w+");
  CHECK(f != nullptr);
  fputs("midland", f);
  rewind(f);
  char word[16] = {};
  CHECK(fgets(word, sizeof word, f) != nullptr);
  CHECK(strcmp(word, "midland") == 0);
  CHECK(fgetc(f) == EOF && feof(f));
  rewind(f);
  CHECK(!feof(f));
  fclose(f);

  // utime: fija las marcas exactas.
  struct utimbuf t = {.actime = 1'000'000'000, .modtime = 1'234'567'890};
  CHECK(utime(path, &t) == 0);
  struct stat st;
  CHECK(stat(path, &st) == 0);
  CHECK(st.st_mtime == 1'234'567'890);
  CHECK(utime(path, nullptr) == 0);
  CHECK(stat(path, &st) == 0 && st.st_mtime > 1'234'567'890);
  unlink(path);

  // mknod: un FIFO no requiere privilegios.
  snprintf(path, sizeof path, "%s/midland-fifo-%d", tmp, (int)getpid());
  CHECK(mknod(path, S_IFIFO | 0600, 0) == 0);
  CHECK(stat(path, &st) == 0 && S_ISFIFO(st.st_mode));
  CHECK(mknod(path, S_IFIFO | 0600, 0) == -1 && errno == EEXIST);
  unlink(path);

  // mkfifo / mkfifoat (la pide anv): FIFO, permisos según la umask, EEXIST si ya está.
  snprintf(path, sizeof path, "%s/midland-fifo2-%d", tmp, (int)getpid());
  CHECK(mkfifo(path, 0600) == 0);
  CHECK(stat(path, &st) == 0 && S_ISFIFO(st.st_mode) && (st.st_mode & 0777) == 0600);
  CHECK(mkfifoat(AT_FDCWD, path, 0600) == -1 && errno == EEXIST);
  unlink(path);

  // Socket AF_UNIX: servidor con bind/listen, cliente con connect, accept y un mensaje.
  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  snprintf(addr.sun_path, sizeof addr.sun_path, "%s/midland-sock-%d", tmp, (int)getpid());
  int srv = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (srv < 0 && errno == EPERM) {
    // Un sandbox (seccomp) que prohíbe AF_UNIX. 77 = SKIP para meson: no se reporta como OK.
    printf("SKIP: socket(AF_UNIX) prohibido por el entorno (EPERM)\n");
    return 77;
  }
  CHECK(srv >= 0);
  CHECK(bind(srv, (struct sockaddr *)&addr, sizeof addr) == 0);
  CHECK(listen(srv, 1) == 0);
  int cli = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  CHECK(connect(cli, (struct sockaddr *)&addr, sizeof addr) == 0);
  int conn = accept4(srv, nullptr, nullptr, SOCK_CLOEXEC);
  CHECK(conn >= 0);
  CHECK(write(cli, "hola", 4) == 4);
  char buf[8] = {};
  CHECK(read(conn, buf, sizeof buf) == 4 && memcmp(buf, "hola", 4) == 0);
  close(conn);
  close(cli);
  close(srv);
  unlink(addr.sun_path);

  printf("fs_socket: mkstemps, rewind, utime, mknod, bind/listen/connect/accept\n");
  return 0;
}
