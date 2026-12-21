// Directorios: readdir ve los archivos creados con su d_type, rewinddir vuelve a empezar,
// fdopendir y fstatat sobre dirfd funcionan, y opendir de un archivo da ENOTDIR.

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(cond)                                                    \
  do {                                                                 \
    if (!(cond)) {                                                     \
      printf("FALLA %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
      return 1;                                                        \
    }                                                                  \
  } while (0)

enum { FILES = 300 };  // más de lo que entra en un getdents64: fuerza varias lecturas

static int count(DIR *d, int *regs, int *dirs) {
  *regs = *dirs = 0;
  struct dirent *e;
  while ((e = readdir(d)) != nullptr) {
    if (e->d_type == DT_REG && strncmp(e->d_name, "f", 1) == 0)
      (*regs)++;
    if (e->d_type == DT_DIR && strcmp(e->d_name, "sub") == 0)
      (*dirs)++;
  }
  return 0;
}

int main(void) {
  const char *tmp = getenv("TMPDIR");
  if (tmp == nullptr)
    tmp = "/tmp";
  char dir[512], path[600];
  snprintf(dir, sizeof dir, "%s/midland-dirent-%d", tmp, (int)getpid());
  CHECK(mkdir(dir, 0700) == 0);
  for (int i = 0; i < FILES; i++) {
    snprintf(path, sizeof path, "%s/f%04d-con-un-nombre-largo-para-llenar-el-buffer", dir, i);
    int fd = open(path, O_CREAT | O_WRONLY | O_CLOEXEC, 0600);
    CHECK(fd >= 0);
    close(fd);
  }
  snprintf(path, sizeof path, "%s/sub", dir);
  CHECK(mkdir(path, 0700) == 0);

  DIR *d = opendir(dir);
  CHECK(d != nullptr);
  int regs, dirs;
  count(d, &regs, &dirs);
  CHECK(regs == FILES && dirs == 1);
  rewinddir(d);
  count(d, &regs, &dirs);
  CHECK(regs == FILES && dirs == 1);

  // fstatat relativo al dirfd.
  struct stat st;
  CHECK(fstatat(dirfd(d), "sub", &st, AT_SYMLINK_NOFOLLOW) == 0 && S_ISDIR(st.st_mode));
  CHECK(fstatat(dirfd(d), "f0000-con-un-nombre-largo-para-llenar-el-buffer", &st, 0) == 0);
  CHECK(S_ISREG(st.st_mode) && st.st_size == 0);
  CHECK(fstatat(dirfd(d), "no-existe", &st, 0) == -1 && errno == ENOENT);
  CHECK(closedir(d) == 0);

  // fdopendir toma el fd; opendir de un archivo da ENOTDIR.
  int fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  d = fdopendir(fd);
  CHECK(d != nullptr && dirfd(d) == fd);
  closedir(d);
  snprintf(path, sizeof path, "%s/f0000-con-un-nombre-largo-para-llenar-el-buffer", dir);
  CHECK(opendir(path) == nullptr && errno == ENOTDIR);

  // Limpieza.
  for (int i = 0; i < FILES; i++) {
    snprintf(path, sizeof path, "%s/f%04d-con-un-nombre-largo-para-llenar-el-buffer", dir, i);
    unlink(path);
  }
  snprintf(path, sizeof path, "%s/sub", dir);
  rmdir(path);
  rmdir(dir);
  printf("dirent: %d archivos con d_type, rewinddir, fdopendir, fstatat, ENOTDIR\n", FILES);
  return 0;
}
