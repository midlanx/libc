// getpw{uid,nam}[_r] sobre /etc/passwd y getgr{gid,nam}_r sobre /etc/group. Una entrada por línea (passwd(5), group(5)):
//   nombre:contraseña:uid:gid:gecos:home:shell
//   nombre:contraseña:gid:miembro,miembro,…
// Las líneas mal formadas se saltean. Los campos se copian al buffer del que llama, como pide
// POSIX: el resultado de las _r no apunta a memoria propia ni estática.

#include <errno.h>
#include <grp.h>
#include <pwd.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "internal/text_file.h"

enum { PW_FIELDS = 7, GR_FIELDS = 4 };

// Parte la línea en sus n campos, in place. Devuelve false si no tiene exactamente n.
static bool split(char *line, char *field[], int n) {
  int i = 0;
  field[i++] = line;
  for (char *p = line; *p != '\0'; p++) {
    if (*p != ':')
      continue;
    if (i == n)
      return false;
    *p = '\0';
    field[i++] = p + 1;
  }
  return i == n;
}

static bool parse_id(const char *s, unsigned *out) {
  if (*s < '0' || *s > '9') // strtoul acepta "-1" y espacios
    return false;
  char *end;
  errno = 0;
  unsigned long v = strtoul(s, &end, 10);
  *out = (unsigned)v;
  return errno == 0 && *end == '\0' && v <= UINT32_MAX;
}

// El buffer del que llama: se llena desde el principio.
struct arena {
  char *buf;
  size_t size, used;
};
static char *put(struct arena *a, const char *s) {
  size_t len = strlen(s) + 1;
  if (len > a->size - a->used)
    return nullptr;
  char *p = memcpy(a->buf + a->used, s, len);
  a->used += len;
  return p;
}

// Por nombre si `name` no es nulo; si no, por id.
static bool match(const char *line_name, unsigned line_id, const char *name, unsigned id) {
  return name != nullptr ? strcmp(line_name, name) == 0 : line_id == id;
}

static int find_passwd(const char *name, uid_t uid, struct passwd *pwd, struct arena a, struct passwd **result) {
  *result = nullptr;
  int saved_errno = errno;
  FILE *f = midland_open_text("/etc/passwd");
  if (f == nullptr) {
    int err = errno;
    errno = saved_errno;
    return err == ENOENT ? 0 : err; // sin el archivo: "no encontrado", no un error
  }
  char line[MIDLAND_LINE_MAX];
  int ret = 0;
  while (midland_next_line(f, line) != nullptr) {
    char *field[PW_FIELDS];
    unsigned line_uid, line_gid;
    if (!split(line, field, PW_FIELDS) || !parse_id(field[2], &line_uid) || !parse_id(field[3], &line_gid) ||
        !match(field[0], line_uid, name, uid))
      continue;
    *pwd = (struct passwd){
        .pw_name = put(&a, field[0]),
        .pw_passwd = put(&a, field[1]),
        .pw_uid = (uid_t)line_uid,
        .pw_gid = (gid_t)line_gid,
        .pw_gecos = put(&a, field[4]),
        .pw_dir = put(&a, field[5]),
        .pw_shell = put(&a, field[6]),
    };
    if (pwd->pw_name && pwd->pw_passwd && pwd->pw_gecos && pwd->pw_dir && pwd->pw_shell)
      *result = pwd;
    else
      ret = ERANGE;
    break;
  }
  fclose(f);
  errno = saved_errno;
  return ret;
}

int getpwuid_r(uid_t uid, struct passwd *restrict pwd, char *restrict buf, size_t size,
               struct passwd **restrict result) {
  return find_passwd(nullptr, uid, pwd, (struct arena){.buf = buf, .size = size}, result);
}

int getpwnam_r(const char *restrict name, struct passwd *restrict pwd, char *restrict buf, size_t size,
               struct passwd **restrict result) {
  return find_passwd(name, 0, pwd, (struct arena){.buf = buf, .size = size}, result);
}

// Las que no llevan buffer: uno por hilo, del malloc, porque el TLS se paga en cada hilo aunque no las use. Lo que se
// pierde al terminar un hilo que las usó es ese buffer.
static thread_local struct shared {
  struct passwd pwd;
  char buf[MIDLAND_LINE_MAX];
} *shared;

static struct passwd *lookup(const char *name, uid_t uid) {
  if (shared == nullptr && (shared = malloc(sizeof *shared)) == nullptr)
    return nullptr;
  struct passwd *r;
  int err = find_passwd(name, uid, &shared->pwd, (struct arena){.buf = shared->buf, .size = sizeof shared->buf}, &r);
  if (err != 0)
    errno = err;
  return r;
}
struct passwd *getpwuid(uid_t uid) { return lookup(nullptr, uid); }
struct passwd *getpwnam(const char *name) { return lookup(name, 0); }

static int find_group(const char *name, gid_t gid, struct group *grp, struct arena a, struct group **result) {
  *result = nullptr;
  int saved_errno = errno;
  FILE *f = midland_open_text("/etc/group");
  if (f == nullptr) {
    int err = errno;
    errno = saved_errno;
    return err == ENOENT ? 0 : err;
  }
  char line[MIDLAND_LINE_MAX];
  int ret = 0;
  while (midland_next_line(f, line) != nullptr) {
    char *field[GR_FIELDS];
    unsigned line_gid;
    if (!split(line, field, GR_FIELDS) || !parse_id(field[2], &line_gid) || !match(field[0], line_gid, name, gid))
      continue;
    // El arreglo de miembros va primero en el buffer, alineado; los textos, después.
    size_t members = 0;
    for (char *p = field[3]; *p != '\0'; p += strcspn(p, ","), p += *p == ',')
      members += *p != ',';
    size_t pad = -(uintptr_t)a.buf % alignof(char *);
    size_t need = pad + (members + 1) * sizeof(char *);
    ret = ERANGE;
    if (need > a.size)
      break;
    char **mem = (char **)(void *)(a.buf + pad);
    a.used = need;
    size_t i = 0;
    for (char *p = field[3], *next; *p != '\0'; p = next) {
      next = p + strcspn(p, ",");
      if (*next == ',')
        *next++ = '\0';
      if (*p != '\0' && (mem[i++] = put(&a, p)) == nullptr)
        goto fin;
    }
    mem[i] = nullptr;
    *grp = (struct group){
        .gr_name = put(&a, field[0]), .gr_passwd = put(&a, field[1]), .gr_gid = (gid_t)line_gid, .gr_mem = mem};
    if (grp->gr_name && grp->gr_passwd) {
      *result = grp;
      ret = 0;
    }
    break;
  }
fin:
  fclose(f);
  errno = saved_errno;
  return ret;
}

int getgrgid_r(gid_t gid, struct group *restrict grp, char *restrict buf, size_t size,
               struct group **restrict result) {
  return find_group(nullptr, gid, grp, (struct arena){.buf = buf, .size = size}, result);
}
int getgrnam_r(const char *restrict name, struct group *restrict grp, char *restrict buf, size_t size,
               struct group **restrict result) {
  return find_group(name, 0, grp, (struct arena){.buf = buf, .size = size}, result);
}
