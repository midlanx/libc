// getpwuid_r sobre /etc/passwd. Formato por línea (passwd(5)):
//   nombre:contraseña:uid:gid:gecos:home:shell
// Las líneas mal formadas se saltean. Los campos se copian al buffer del que llama, como pide
// POSIX: el resultado no apunta a memoria propia ni estática.

#include <errno.h>
#include <fcntl.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { FIELDS = 7, LINE_MAX_LEN = 4096 };

// Parte la línea en sus 7 campos, in place. Devuelve false si no tiene exactamente 7.
static bool split(char *line, char *field[FIELDS]) {
  line[strcspn(line, "\n")] = '\0';
  int n = 0;
  field[n++] = line;
  for (char *p = line; *p != '\0'; p++) {
    if (*p != ':')
      continue;
    if (n == FIELDS)
      return false;
    *p = '\0';
    field[n++] = p + 1;
  }
  return n == FIELDS;
}

static bool parse_id(const char *s, unsigned long *out) {
  if (*s == '\0')
    return false;
  char *end;
  errno = 0;
  *out = strtoul(s, &end, 10);
  return errno == 0 && *end == '\0';
}

int getpwuid_r(uid_t uid, struct passwd *restrict pwd, char *restrict buf, size_t size,
               struct passwd **restrict result) {
  *result = nullptr;
  int saved_errno = errno;
  // open + fdopen y no fopen("re"): el fopen de LLVM libc 22.1.8 rechaza el modo "e"
  // (close-on-exec) con EINVAL.
  int fd = open("/etc/passwd", O_RDONLY | O_CLOEXEC);
  FILE *f = fd < 0 ? nullptr : fdopen(fd, "r");
  if (f == nullptr) {
    int err = errno;
    if (fd >= 0)
      close(fd);
    errno = saved_errno;
    return err == ENOENT ? 0 : err;  // sin /etc/passwd: "no encontrado", no un error
  }

  char line[LINE_MAX_LEN];
  int ret = 0;
  while (fgets(line, sizeof line, f) != nullptr) {
    char *field[FIELDS];
    unsigned long line_uid, line_gid;
    if (!split(line, field) || !parse_id(field[2], &line_uid) || !parse_id(field[3], &line_gid))
      continue;
    if (line_uid != uid)
      continue;

    // Copiar los 5 campos de texto al buffer del que llama.
    char **dest[] = {&pwd->pw_name, &pwd->pw_passwd, &pwd->pw_gecos, &pwd->pw_dir,
                     &pwd->pw_shell};
    const int src[] = {0, 1, 4, 5, 6};
    size_t used = 0;
    for (size_t i = 0; i < sizeof src / sizeof src[0]; i++) {
      size_t len = strlen(field[src[i]]) + 1;
      if (used + len > size) {
        ret = ERANGE;
        break;
      }
      memcpy(buf + used, field[src[i]], len);
      *dest[i] = buf + used;
      used += len;
    }
    if (ret == 0) {
      pwd->pw_uid = (uid_t)line_uid;
      pwd->pw_gid = (gid_t)line_gid;
      *result = pwd;
    }
    break;
  }
  fclose(f);
  errno = saved_errno;
  return ret;
}
