// fts_*, los atributos extendidos, futimens, utimensat, renameat y mktemp.

#include <fcntl.h>
#include <fts.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <unistd.h>

#include "check.h"

static void touch(const char *path) { close(open(path, O_CREAT | O_WRONLY, 0600)); }

static int by_name(const FTSENT **a, const FTSENT **b) { return strcmp((*a)->fts_name, (*b)->fts_name); }
static int by_name_reversed(const FTSENT **a, const FTSENT **b) { return -by_name(a, b); }

// Recorre y deja una línea por entrada: "tipo:nombre ".
static void walk(FTS *f, char *out, size_t size, const char *skip) {
  static const char *const names[] = {"?",   "D",  "DC", "DEF", "DNR",  "DOT", "DP",
                                      "ERR", "F", "INIT", "NS", "NSOK", "SL",  "SLNONE"};
  FTSENT *e;
  size_t n = 0;
  out[0] = '\0';
  while ((e = fts_read(f)) != nullptr) {
    n += (size_t)snprintf(out + n, size - n, "%s:%s ", names[e->fts_info], e->fts_name);
    if (skip != nullptr && e->fts_info == FTS_D && strcmp(e->fts_name, skip) == 0)
      CHECK(fts_set(f, e, FTS_SKIP) == 0);
  }
}

static void expect_walk(char *root, int options, int (*cmp)(const FTSENT **, const FTSENT **), const char *skip,
                        const char *want) {
  char got[1024];
  FTS *f = fts_open((char *[]){root, nullptr}, options, cmp);
  CHECK(f != nullptr);
  if (f == nullptr)
    return;
  walk(f, got, sizeof got, skip);
  CHECK(errno == 0);
  if (strcmp(got, want) != 0) {
    printf("FALLA fts:\n  dio      %s\n  esperaba %s\n", got, want);
    fails++;
  }
  CHECK(fts_close(f) == 0);
}

// root/{a/{b/f, g}, h, roto -> nada, vuelta -> .}
static void test_fts(char *root) {
  CHECK(chdir(root) == 0);
  CHECK(mkdir("a", 0700) == 0 && mkdir("a/b", 0700) == 0);
  touch("a/b/f");
  touch("a/g");
  touch("h");
  CHECK(symlink("nada", "roto") == 0 && symlink(".", "vuelta") == 0);
  CHECK(chdir("/") == 0);
  char want[512];
  const char *r = strrchr(root, '/') + 1;

  snprintf(want, sizeof want, "D:%s D:a D:b F:f DP:b F:g DP:a F:h SL:roto SL:vuelta DP:%s ", r, r);
  expect_walk(root, FTS_PHYSICAL, by_name, nullptr, want);
  snprintf(want, sizeof want, "D:%s SL:vuelta SL:roto F:h D:a F:g D:b F:f DP:b DP:a DP:%s ", r, r);
  expect_walk(root, FTS_PHYSICAL | FTS_NOCHDIR, by_name_reversed, nullptr, want);
  snprintf(want, sizeof want, "D:%s D:a DP:a F:h SL:roto SL:vuelta DP:%s ", r, r);
  expect_walk(root, FTS_PHYSICAL, by_name, "a", want);
  // Siguiendo enlaces: el roto se distingue, y el que vuelve para arriba es un ciclo, no una recursión sin fin.
  snprintf(want, sizeof want, "D:%s D:a D:b F:f DP:b F:g DP:a F:h SLNONE:roto DC:vuelta DP:%s ", r, r);
  expect_walk(root, FTS_LOGICAL, by_name, nullptr, want);
  snprintf(want, sizeof want, "D:%s D:a D:b NSOK:f DP:b NSOK:g DP:a NSOK:h SL:roto SL:vuelta DP:%s ", r, r);
  expect_walk(root, FTS_PHYSICAL | FTS_NOSTAT, by_name, nullptr, want);

  // Rutas, niveles, stat y padre.
  char path[512];
  snprintf(path, sizeof path, "%s/a/b/f", root);
  FTS *f = fts_open((char *[]){root, nullptr}, FTS_PHYSICAL | FTS_XDEV, nullptr);
  bool seen = false;
  for (FTSENT *e; (e = fts_read(f)) != nullptr;)
    if (strcmp(e->fts_name, "f") == 0) {
      struct stat st;
      seen = true;
      CHECK(strcmp(e->fts_path, path) == 0 && strcmp(e->fts_accpath, path) == 0 && e->fts_pathlen == strlen(path));
      CHECK(e->fts_level == 3 && strcmp(e->fts_parent->fts_name, "b") == 0);
      CHECK(stat(path, &st) == 0 && st.st_ino == e->fts_statp->st_ino && st.st_ino == e->fts_ino);
      CHECK(fts_set(f, e, 99) != 0 && errno == EINVAL);
      break; // cerrar a mitad de camino libera todo
    }
  CHECK(seen);
  CHECK(fts_close(f) == 0);

  // FTS_FOLLOW sobre un enlace, FTS_AGAIN, un argumento que no existe, y un directorio que no se puede leer.
  snprintf(path, sizeof path, "%s/vuelta", root);
  f = fts_open((char *[]){path, nullptr}, FTS_PHYSICAL, by_name);
  FTSENT *e = fts_read(f);
  CHECK(e->fts_info == FTS_SL && fts_set(f, e, FTS_AGAIN) == 0 && fts_read(f) == e && e->fts_info == FTS_SL);
  CHECK(fts_set(f, e, FTS_FOLLOW) == 0 && fts_read(f) == e && e->fts_info == FTS_D);
  e = fts_read(f);
  CHECK(e != nullptr && strcmp(e->fts_name, "a") == 0);
  CHECK(fts_close(f) == 0);
  snprintf(path, sizeof path, "%s/no-existe", root);
  f = fts_open((char *[]){path, nullptr}, FTS_PHYSICAL, nullptr);
  e = fts_read(f);
  CHECK(e != nullptr && e->fts_info == FTS_NS && e->fts_errno == ENOENT);
  CHECK(fts_read(f) == nullptr && errno == 0 && fts_close(f) == 0);
  if (geteuid() != 0) {
    snprintf(path, sizeof path, "%s/a/b", root);
    CHECK(chmod(path, 0) == 0);
    f = fts_open((char *[]){path, nullptr}, FTS_PHYSICAL, nullptr);
    CHECK(fts_read(f)->fts_info == FTS_D);
    e = fts_read(f);
    CHECK(e != nullptr && e->fts_info == FTS_DNR && e->fts_errno == EACCES);
    CHECK(fts_read(f) == nullptr && fts_close(f) == 0);
    CHECK(chmod(path, 0700) == 0);
  }
  CHECK(fts_open((char *[]){root, nullptr}, 0, nullptr) == nullptr && errno == EINVAL);
  CHECK(fts_open((char *[]){root, nullptr}, FTS_PHYSICAL | FTS_LOGICAL, nullptr) == nullptr && errno == EINVAL);

  // Muchas entradas: el orden vale para todas, y no se pierde ninguna.
  snprintf(path, sizeof path, "%s/muchas", root);
  CHECK(mkdir(path, 0700) == 0);
  for (int i = 0; i < 3000; i++) {
    snprintf(path, sizeof path, "%s/muchas/%04d", root, i);
    touch(path);
  }
  snprintf(path, sizeof path, "%s/muchas", root);
  f = fts_open((char *[]){path, nullptr}, FTS_PHYSICAL, by_name);
  int n = 0;
  while ((e = fts_read(f)) != nullptr)
    if (e->fts_info == FTS_F)
      n += atoi(e->fts_name) == n;
  CHECK(n == 3000 && fts_close(f) == 0);
}

static bool has(const char *list, ssize_t n, const char *name) {
  for (const char *p = list; p < list + n; p += strlen(p) + 1)
    if (strcmp(p, name) == 0)
      return true;
  return false;
}

static void test_xattr(void) {
  touch("x");
  char buf[256];
  if (setxattr("x", "user.midland", "uno", 3, 0) != 0 && errno == ENOTSUP) {
    // El sistema de archivos no los tiene: se prueba que el error llega.
    printf("AVISO: sin atributos extendidos en este sistema de archivos (ENOTSUP)\n");
    CHECK(getxattr("x", "user.midland", buf, sizeof buf) == -1 && errno == ENOTSUP);
    return;
  }
  CHECK(symlink("x", "lx") == 0);
  int fd = open("x", O_RDWR);
  CHECK(getxattr("x", "user.midland", buf, sizeof buf) == 3 && memcmp(buf, "uno", 3) == 0);
  CHECK(getxattr("lx", "user.midland", nullptr, 0) == 3);
  CHECK(lgetxattr("x", "user.midland", buf, sizeof buf) == 3);
  CHECK(lgetxattr("lx", "user.midland", buf, sizeof buf) == -1); // el enlace no lo tiene
  CHECK(fgetxattr(fd, "user.midland", buf, 1) == -1 && errno == ERANGE);
  CHECK(setxattr("x", "user.midland", "dos", 3, XATTR_CREATE) == -1 && errno == EEXIST);
  CHECK(fsetxattr(fd, "user.midland", "tres", 4, XATTR_REPLACE) == 0);
  CHECK(fgetxattr(fd, "user.midland", buf, sizeof buf) == 4 && memcmp(buf, "tres", 4) == 0);
  CHECK(lsetxattr("x", "user.otro", "", 0, 0) == 0);
  CHECK(lsetxattr("lx", "user.otro", "", 0, 0) == -1);
  ssize_t n = listxattr("x", buf, sizeof buf);
  CHECK(n > 0 && has(buf, n, "user.midland") && has(buf, n, "user.otro"));
  CHECK(flistxattr(fd, nullptr, 0) == n && llistxattr("x", buf, sizeof buf) == n);
  n = llistxattr("lx", buf, sizeof buf);
  CHECK(n >= 0 && !has(buf, n, "user.midland"));
  CHECK(removexattr("x", "user.midland") == 0 && fremovexattr(fd, "user.otro") == 0);
  CHECK(lremovexattr("x", "user.otro") == -1 && errno == ENODATA);
  close(fd);
}

static void test_times(void) {
  touch("t");
  int fd = open("t", O_RDWR);
  struct stat st;
  CHECK(futimens(fd, (struct timespec[2]){{.tv_sec = 1000, .tv_nsec = 1}, {.tv_sec = 2000, .tv_nsec = 999'999'999}}) == 0);
  CHECK(fstat(fd, &st) == 0 && st.st_atim.tv_sec == 1000 && st.st_mtim.tv_sec == 2000 && st.st_mtim.tv_nsec == 999'999'999);
  CHECK(futimens(fd, (struct timespec[2]){{.tv_nsec = UTIME_OMIT}, {.tv_nsec = UTIME_NOW}}) == 0);
  CHECK(fstat(fd, &st) == 0 && st.st_atim.tv_sec == 1000 && st.st_mtim.tv_sec > 1'700'000'000);
  CHECK(futimens(fd, nullptr) == 0 && fstat(fd, &st) == 0 && st.st_atim.tv_sec > 1'700'000'000);
  CHECK(futimens(-1, nullptr) == -1 && errno == EBADF);
  CHECK(symlink("t", "lt") == 0);
  CHECK(utimensat(AT_FDCWD, "lt", (struct timespec[2]){{.tv_sec = 5}, {.tv_sec = 6}}, AT_SYMLINK_NOFOLLOW) == 0);
  CHECK(lstat("lt", &st) == 0 && st.st_mtim.tv_sec == 6 && stat("t", &st) == 0 && st.st_mtim.tv_sec != 6);
  CHECK(utimensat(fd, nullptr, nullptr, 0) == -1 && errno == EINVAL);
  close(fd);
}

static void test_renameat(void) {
  CHECK(mkdir("de", 0700) == 0 && mkdir("a2", 0700) == 0);
  touch("de/uno");
  int de = open("de", O_RDONLY | O_DIRECTORY), a = open("a2", O_RDONLY | O_DIRECTORY);
  CHECK(renameat(de, "uno", a, "dos") == 0 && access("a2/dos", F_OK) == 0 && access("de/uno", F_OK) != 0);
  CHECK(renameat(de, "uno", AT_FDCWD, "x") == -1 && errno == ENOENT);
  close(de);
  close(a);
}

static void test_mktemp(void) {
  char a[] = "m-XXXXXX", b[] = "m-XXXXXX", bad[] = "corto", nodir[] = "no/hay/XXXXXX";
  CHECK(mktemp(a) == a && strstr(a, "XXXXXX") == nullptr && access(a, F_OK) != 0);
  CHECK(mktemp(b) == b && strcmp(a, b) != 0);
  CHECK(mktemp(bad)[0] == '\0' && errno == EINVAL);
  (void)nodir;
}

int main(void) {
  const char *tmp = getenv("TMPDIR");
  char dir[256], root[300];
  snprintf(dir, sizeof dir, "%s/midland-files-XXXXXX", tmp != nullptr ? tmp : "/tmp");
  CHECK(mktemp(dir) == dir && mkdir(dir, 0700) == 0);
  snprintf(root, sizeof root, "%s/raiz", dir);
  CHECK(mkdir(root, 0700) == 0);
  test_fts(root);
  CHECK(chdir(dir) == 0);
  test_xattr();
  test_times();
  test_renameat();
  test_mktemp();

  // Borrar todo con fts, que es para lo que lo usa Foundation.
  CHECK(chdir("/") == 0);
  FTS *f = fts_open((char *[]){dir, nullptr}, FTS_PHYSICAL, nullptr);
  for (FTSENT *e; (e = fts_read(f)) != nullptr;)
    if (e->fts_info != FTS_D)
      CHECK((e->fts_info == FTS_DP ? rmdir(e->fts_accpath) : unlink(e->fts_accpath)) == 0);
  fts_close(f);
  CHECK(access(dir, F_OK) != 0);
  FINISH("files_extra");
}
