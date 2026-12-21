// realpath, mkstemp/mkostemp, getline/getdelim, basename/dirname, st_mtime, major/minor.

#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <sys/stat.h>
#include <sys/sysmacros.h>

#define CHECK(cond)                                                    \
  do {                                                                 \
    if (!(cond)) {                                                     \
      printf("FALLA %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
      return 1;                                                        \
    }                                                                  \
  } while (0)

// Directorio para los temporales: $TMPDIR si existe (el sandbox de CI no deja escribir /tmp).
static void tmpl(char *out, size_t cap, const char *name) {
  const char *dir = getenv("TMPDIR");
  snprintf(out, cap, "%s/midland_%s_XXXXXX", dir != nullptr && dir[0] != '\0' ? dir : "/tmp", name);
}

// basename/dirname modifican su argumento: se trabaja sobre una copia.
static const char *base_of(const char *in) {
  static char buf[64];
  snprintf(buf, sizeof buf, "%s", in);
  return basename(buf);
}

static const char *dir_of(const char *in) {
  static char buf[64];
  snprintf(buf, sizeof buf, "%s", in);
  return dirname(buf);
}

static int test_libgen(void) {
  CHECK(strcmp(dir_of("/usr/lib"), "/usr") == 0);
  CHECK(strcmp(base_of("/usr/lib"), "lib") == 0);
  CHECK(strcmp(dir_of("/usr/"), "/") == 0);
  CHECK(strcmp(base_of("/usr/"), "usr") == 0);
  CHECK(strcmp(dir_of("usr"), ".") == 0);
  CHECK(strcmp(base_of("usr"), "usr") == 0);
  CHECK(strcmp(dir_of("/"), "/") == 0);
  CHECK(strcmp(base_of("/"), "/") == 0);
  CHECK(strcmp(dir_of("//"), "/") == 0);
  CHECK(strcmp(dir_of("."), ".") == 0);
  CHECK(strcmp(base_of(".."), "..") == 0);
  CHECK(strcmp(dir_of("a/b/c"), "a/b") == 0);
  CHECK(strcmp(dir_of("a//b///c//"), "a//b") == 0);
  CHECK(strcmp(base_of("a//b///c//"), "c") == 0);
  CHECK(strcmp(dir_of("/a"), "/") == 0);
  CHECK(strcmp(dir_of("///a"), "/") == 0);
  CHECK(strcmp(dir_of(""), ".") == 0);
  CHECK(strcmp(base_of(""), ".") == 0);
  CHECK(strcmp(dirname(nullptr), ".") == 0);
  CHECK(strcmp(basename(nullptr), ".") == 0);
  return 0;
}

static int test_realpath(void) {
  char cwd[PATH_MAX];
  CHECK(getcwd(cwd, sizeof cwd) == cwd);

  // "." es el cwd, con buffer propio y con buffer asignado por la función.
  char buf[PATH_MAX];
  CHECK(realpath(".", buf) == buf);
  CHECK(strcmp(buf, cwd) == 0 || buf[0] == '/');
  char *heap = realpath(".", nullptr);
  CHECK(heap != nullptr && strcmp(heap, buf) == 0);
  free(heap);

  CHECK(strcmp(realpath("/", buf), "/") == 0);
  CHECK(strcmp(realpath("/.", buf), "/") == 0);
  CHECK(strcmp(realpath("/usr/..", buf), "/") == 0 || access("/usr", F_OK) != 0);

  // Inexistente, vacío y nulo.
  errno = 0;
  CHECK(realpath("/no/existe/midland", buf) == nullptr && errno == ENOENT);
  errno = 0;
  CHECK(realpath("", buf) == nullptr && errno == ENOENT);
  errno = 0;
  CHECK(realpath(nullptr, buf) == nullptr && errno == EINVAL);

  // Symlink, "." y ".." intermedios sobre un temporal propio.
  char dir[PATH_MAX];
  char *want;
  tmpl(dir, sizeof dir, "rp");
  int fd = mkstemp(dir);
  CHECK(fd >= 0);
  close(fd);
  char link[PATH_MAX];
  snprintf(link, sizeof link, "%s.lnk", dir);
  unlink(link);
  CHECK(symlink(dir, link) == 0);
  char *r = realpath(link, nullptr);
  want = realpath(dir, nullptr);
  CHECK(r != nullptr && want != nullptr && strcmp(r, want) == 0);
  free(want);
  free(r);
  // "." y ".." intermedios: <dir del archivo>/../<nombre de ese dir>//./<archivo>.
  char c1[PATH_MAX], c2[PATH_MAX], c3[PATH_MAX], odd[2 * PATH_MAX];
  snprintf(c1, sizeof c1, "%s", dir);
  snprintf(c2, sizeof c2, "%s", dir);
  char *parent = dirname(c1);
  snprintf(c3, sizeof c3, "%s", parent);
  snprintf(odd, sizeof odd, "%s/../%s//./%s", parent, basename(c3), basename(c2));
  want = realpath(dir, nullptr);
  CHECK(want != nullptr);
  r = realpath(odd, nullptr);
  CHECK(r != nullptr && strcmp(r, want) == 0);
  free(r);
  free(want);
  unlink(link);
  unlink(dir);
  return 0;
}

static int test_mkstemp(void) {
  char a[PATH_MAX], b[PATH_MAX], c[PATH_MAX];
  tmpl(a, sizeof a, "mk");
  tmpl(b, sizeof b, "mk");
  size_t pre = strlen(a) - 6;
  int fa = mkstemp(a);
  int fb = mkstemp(b);
  CHECK(fa >= 0 && fb >= 0 && fa != fb);
  CHECK(strcmp(a, b) != 0);
  CHECK(strncmp(a, b, pre) == 0);
  CHECK(strcmp(a + pre, "XXXXXX") != 0);
  struct stat st;
  CHECK(fstat(fa, &st) == 0);
  CHECK((st.st_mode & 0777) == 0600 && S_ISREG(st.st_mode));
  CHECK(write(fa, "hola", 4) == 4);
  CHECK(access(a, F_OK) == 0);

  // O_CLOEXEC vía mkostemp.
  tmpl(c, sizeof c, "mk");
  int fc = mkostemp(c, O_CLOEXEC);
  CHECK(fc >= 0);
  CHECK((fcntl(fc, F_GETFD) & FD_CLOEXEC) != 0);
  CHECK((fcntl(fa, F_GETFD) & FD_CLOEXEC) == 0);

  // Muchos distintos.
  char names[50][PATH_MAX];
  for (int i = 0; i < 50; i++) {
    tmpl(names[i], sizeof names[i], "mk");
    int f = mkstemp(names[i]);
    CHECK(f >= 0);
    close(f);
    for (int j = 0; j < i; j++)
      CHECK(strcmp(names[i], names[j]) != 0);
    unlink(names[i]);
  }

  // Template inválido: errno EINVAL y sin crear nada.
  char bad1[] = "/tmp/midland_mk_XXXXX";
  char bad2[] = "/tmp/midland_mk_XXXXXXz";  // no crean nada: fallan antes de abrir
  char bad3[] = "XXX";
  errno = 0;
  CHECK(mkstemp(bad1) == -1 && errno == EINVAL);
  errno = 0;
  CHECK(mkstemp(bad2) == -1 && errno == EINVAL);
  errno = 0;
  CHECK(mkstemp(bad3) == -1 && errno == EINVAL);
  // Directorio inexistente: el error del open sube, y el template vuelve a XXXXXX.
  char nodir[] = "/no/existe/midland_XXXXXX";
  errno = 0;
  CHECK(mkstemp(nodir) == -1 && errno == ENOENT);
  CHECK(strcmp(nodir + 19, "XXXXXX") == 0);

  close(fa);
  close(fb);
  close(fc);
  unlink(a);
  unlink(b);
  unlink(c);
  return 0;
}

static int test_getline(void) {
  char path[PATH_MAX];
  tmpl(path, sizeof path, "gl");
  int fd = mkstemp(path);
  CHECK(fd >= 0);
  // Una línea larga (fuerza crecer el buffer), una vacía, una con NUL embebido y una sin '\n'.
  char big[1001];
  memset(big, 'z', 1000);
  big[1000] = '\0';
  FILE *w = fdopen(fd, "w");
  CHECK(w != nullptr);
  fprintf(w, "primera\n%s\n\nA", big);
  fputc('\0', w);
  fputs("B\nultima", w);
  fclose(w);

  FILE *f = fopen(path, "r");
  CHECK(f != nullptr);
  char *line = nullptr;
  size_t cap = 0;
  CHECK(getline(&line, &cap, f) == 8);
  CHECK(strcmp(line, "primera\n") == 0 && cap >= 9);
  CHECK(getline(&line, &cap, f) == 1001);
  CHECK(strlen(line) == 1001 && line[1000] == '\n' && cap >= 1002);
  CHECK(getline(&line, &cap, f) == 1 && strcmp(line, "\n") == 0);
  CHECK(getline(&line, &cap, f) == 4);
  CHECK(line[0] == 'A' && line[1] == '\0' && line[2] == 'B' && line[3] == '\n' && line[4] == '\0');
  CHECK(getline(&line, &cap, f) == 6 && strcmp(line, "ultima") == 0);
  CHECK(getline(&line, &cap, f) == -1);
  CHECK(feof(f));
  fclose(f);

  // getdelim con otro delimitador y un buffer del llamador.
  f = fopen(path, "r");
  CHECK(f != nullptr);
  char *mine = malloc(2);
  size_t mcap = 2;
  CHECK(getdelim(&mine, &mcap, 'i', f) == 3);  // "pri"
  CHECK(strcmp(mine, "pri") == 0 && mcap >= 4);
  fclose(f);

  errno = 0;
  CHECK(getline(nullptr, &cap, stdin) == -1 && errno == EINVAL);
  errno = 0;
  CHECK(getline(&line, nullptr, stdin) == -1 && errno == EINVAL);

  free(line);
  free(mine);
  unlink(path);
  return 0;
}

static int test_stat_sysmacros(void) {
  struct stat st;
  CHECK(stat("/", &st) == 0);
  CHECK(st.st_mtime == st.st_mtim.tv_sec);
  CHECK(st.st_atime == st.st_atim.tv_sec);
  CHECK(st.st_ctime == st.st_ctim.tv_sec);
  st.st_mtime = 42;  // es un lvalue: la macro apunta al campo
  CHECK(st.st_mtim.tv_sec == 42);

  // Codificación de Linux: /dev/null es 1:3 (dev_t 0x103).
  CHECK(makedev(1, 3) == 0x103);
  CHECK(major(0x103) == 1 && minor(0x103) == 3);
  // Con valores grandes (más de 12 bits de major y más de 8 de minor) ida y vuelta.
  dev_t big = makedev(0x1234, 0x56789);
  CHECK(major(big) == 0x1234 && minor(big) == 0x56789);
  CHECK(big == (((dev_t)0x1234 & 0xfff) << 8 | ((dev_t)0x1000 << 32) | 0x89 | ((dev_t)0x56700 << 12)));
  if (stat("/dev/null", &st) == 0)
    CHECK(major(st.st_rdev) == 1 && minor(st.st_rdev) == 3);
  return 0;
}

int main(void) {
  if (test_libgen() || test_realpath() || test_mkstemp() || test_getline() ||
      test_stat_sysmacros())
    return 1;
  printf("proc_files ok\n");
  return 0;
}
