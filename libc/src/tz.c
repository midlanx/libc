// La hora local: tzset, tzname, timezone, daylight, localtime[_r], gmtime[_r], mktime, timegm y ctime[_r].
//
// Reemplaza a las de LLVM libc 22.1.8, donde localtime es gmtime: ignoran TZ y /etc/localtime y dan UTC sin avisar. El
// struct tm con tm_gmtoff y tm_zone sale de libc/patches/llvm/0006.
//
// La zona sale de TZ, como dice POSIX: ":Area/Ciudad" o "Area/Ciudad" es un archivo de /usr/share/zoneinfo (o una ruta
// absoluta); si no hay tal archivo, es una regla ("CET-1CEST,M3.5.0,M10.5.0/3"); vacía o inválida, UTC. Sin TZ,
// /etc/localtime. Los archivos son TZif (RFC 9636); de los de versión 2 y siguientes se lee la parte de 64 bits, y para
// las fechas después de la última transición, la regla del final. No hay segundos intercalares: los archivos de
// "right/" no se usan.
//
// tzset, localtime y mktime releen la zona si TZ o /etc/localtime cambiaron. localtime_r no (POSIX no lo pide): sólo la
// lee si nadie la leyó.

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdckdint.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/stat.h>
#include <threads.h>
#include <time.h>
#include <unistd.h>

enum { ZONE_FILE_MAX = 1 << 20, MAX_TYPES = 256, NAME_MAX_LEN = 48, DAY = 86'400 };

struct type {
  int32_t offset; // al este de UTC, en segundos
  bool dst;
  const char *name;
};

// Un extremo del horario de verano en una regla POSIX.
struct change {
  char kind; // 'M' mes.semana.día · 'J' 1-365 sin el 29 de febrero · 'N' 0-365
  int month, week, day;
  int32_t time; // segundos desde la medianoche local; puede ser negativo o pasar de un día (RFC 9636)
};
struct rule {
  bool valid, has_dst;
  struct type std, dst;
  struct change start, end;
};

static struct zone {
  bool loaded;
  char *key;            // el TZ con el que se leyó; nulo si salió de /etc/localtime
  dev_t dev;            // de qué /etc/localtime
  ino_t ino;
  struct timespec mtime;
  size_t n;             // transiciones
  int64_t *at;
  uint8_t *kind;
  int types;
  struct type type[MAX_TYPES];
  struct rule rule;
} zone;
static mtx_t lock; // cero = libre (ver src/pthread_mutex.c)

static char utc_name[] = "UTC";
char *tzname[2] = {utc_name, utc_name};
long timezone;
int daylight;

// Los nombres ("CEST") quedan para siempre: tzname y tm_zone apuntan a ellos y no se sabe quién los tiene. Son pocos y
// no se repiten, así que releer zonas no crece.
static const char *intern(const char *s, size_t n) {
  static struct name {
    struct name *next;
    char text[NAME_MAX_LEN];
  } *names;
  if (n >= NAME_MAX_LEN)
    n = NAME_MAX_LEN - 1;
  for (struct name *p = names; p != nullptr; p = p->next)
    if (strncmp(p->text, s, n) == 0 && p->text[n] == '\0')
      return p->text;
  struct name *p = calloc(1, sizeof *p);
  if (p == nullptr)
    return utc_name;
  memcpy(p->text, s, n);
  p->next = names;
  names = p;
  return p->text;
}

// ---- días y años (calendario gregoriano, con años negativos) ----

static int64_t floor_div(int64_t a, int64_t b) { return a / b - (a % b < 0); }
static bool leap(int64_t y) { return y % 4 == 0 && (y % 100 != 0 || y % 400 == 0); }
static const short month_start[2][13] = {{0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334, 365},
                                         {0, 31, 60, 91, 121, 152, 182, 213, 244, 274, 305, 335, 366}};
// Los días desde 1970-01-01 hasta el 1 de enero de `y`.
static int64_t year_start(int64_t y) {
  int64_t p = y - 1;
  return p * 365 + floor_div(p, 4) - floor_div(p, 100) + floor_div(p, 400) - 719'162;
}

static bool fill_tm(int64_t t, const struct type *z, struct tm *tm) {
  int64_t local;
  if (ckd_add(&local, t, z->offset))
    return false;
  int64_t days = floor_div(local, DAY), rest = local % DAY;
  rest += rest < 0 ? DAY : 0; // no local - days * DAY: cerca de INT64_MIN desborda
  int64_t y = 1970 + floor_div(days, 366);
  if (days < 0)
    y = 1970 + floor_div(days, 365);
  // De una estimación al año exacto: se acerca por el error, que se achica 1460 veces por vuelta.
  for (;;) {
    int64_t off = days - year_start(y);
    if (off < 0)
      y += floor_div(off, 366);
    else if (off >= 365 + leap(y))
      y += off / 366 > 0 ? off / 366 : 1;
    else
      break;
  }
  if (y - 1900 > INT_MAX || y - 1900 < INT_MIN)
    return false;
  int yday = (int)(days - year_start(y)), mon = 0;
  while (yday >= month_start[leap(y)][mon + 1])
    mon++;
  *tm = (struct tm){
      .tm_sec = (int)(rest % 60),
      .tm_min = (int)(rest / 60 % 60),
      .tm_hour = (int)(rest / 3600),
      .tm_mday = yday - month_start[leap(y)][mon] + 1,
      .tm_mon = mon,
      .tm_year = (int)(y - 1900),
      .tm_wday = (int)((days % 7 + 11) % 7), // 1970-01-01 fue jueves
      .tm_yday = yday,
      .tm_isdst = z->dst,
      .tm_gmtoff = z->offset,
      .tm_zone = z->name,
  };
  return true;
}

// ---- la regla POSIX ----

static bool parse_num(const char **s, int min, int max, int *out) {
  const char *p = *s;
  int v = 0;
  if (*p < '0' || *p > '9')
    return false;
  for (; *p >= '0' && *p <= '9'; p++)
    if ((v = v * 10 + (*p - '0')) > max)
      return false;
  *s = p;
  *out = v;
  return v >= min;
}

// [+-]hh[:mm[:ss]]
static bool parse_time(const char **s, int32_t *out) {
  int sign = 1, h, m = 0, sec = 0;
  if (**s == '+' || **s == '-')
    sign = *(*s)++ == '-' ? -1 : 1;
  if (!parse_num(s, 0, 167, &h))
    return false;
  if (**s == ':' && (++*s, !parse_num(s, 0, 59, &m)))
    return false;
  if (**s == ':' && (++*s, !parse_num(s, 0, 59, &sec)))
    return false;
  *out = sign * (h * 3600 + m * 60 + sec);
  return true;
}

// Tres letras o más, o cualquier cosa entre <>.
static bool parse_name(const char **s, const char **out) {
  const char *p = *s;
  size_t n = 0;
  if (*p == '<') {
    p++;
    while (p[n] != '\0' && p[n] != '>')
      n++;
    if (p[n] != '>')
      return false;
    *s = p + n + 1;
  } else {
    while ((p[n] >= 'a' && p[n] <= 'z') || (p[n] >= 'A' && p[n] <= 'Z'))
      n++;
    *s = p + n;
  }
  if (n < 3)
    return false;
  *out = intern(p, n);
  return true;
}

static bool parse_change(const char **s, struct change *c) {
  *c = (struct change){.time = 2 * 3600};
  if (**s == 'M') {
    c->kind = *(*s)++;
    if (!parse_num(s, 1, 12, &c->month) || *(*s)++ != '.' || !parse_num(s, 1, 5, &c->week) || *(*s)++ != '.' ||
        !parse_num(s, 0, 6, &c->day))
      return false;
  } else if (**s == 'J') {
    c->kind = *(*s)++;
    if (!parse_num(s, 1, 365, &c->day))
      return false;
  } else {
    c->kind = 'N';
    if (!parse_num(s, 0, 365, &c->day))
      return false;
  }
  return **s != '/' || (++*s, parse_time(s, &c->time));
}

static struct rule parse_rule(const char *s) {
  struct rule r = {};
  int32_t west;
  if (!parse_name(&s, &r.std.name) || !parse_time(&s, &west))
    return r;
  r.std.offset = -west;
  if (*s != '\0') {
    if (!parse_name(&s, &r.dst.name))
      return r;
    r.dst.dst = r.has_dst = true;
    r.dst.offset = r.std.offset + 3600;
    if (*s != ',' && *s != '\0') {
      if (!parse_time(&s, &west))
        return r;
      r.dst.offset = -west;
    }
    const char *when = *s == '\0' ? ",M3.2.0,M11.1.0" : s; // sin fechas, las de Estados Unidos (como tzcode)
    if (*when++ != ',' || !parse_change(&when, &r.start) || *when++ != ',' || !parse_change(&when, &r.end) ||
        *when != '\0')
      return r;
  }
  r.valid = true;
  return r;
}

// El instante (hora local sin ajustar) del cambio en el año `y`.
static int64_t change_at(const struct change *c, int64_t y) {
  int64_t day = year_start(y);
  if (c->kind == 'J') {
    day += c->day - 1 + (leap(y) && c->day >= 60);
  } else if (c->kind == 'N') {
    day += c->day;
  } else {
    const short *start = month_start[leap(y)];
    int64_t first = day + start[c->month - 1];
    int wday = (int)((first % 7 + 11) % 7);
    int d = (c->day - wday + 7) % 7 + (c->week - 1) * 7;
    if (d >= start[c->month] - start[c->month - 1]) // semana 5 = la última
      d -= 7;
    day = first + d;
  }
  return day * DAY + c->time;
}

static const struct type *rule_type(const struct rule *r, int64_t t) {
  if (!r->has_dst)
    return &r->std;
  struct tm tm;
  if (!fill_tm(t, &r->std, &tm))
    return &r->std;
  int64_t y = tm.tm_year + INT64_C(1900);
  int64_t a = change_at(&r->start, y) - r->std.offset, b = change_at(&r->end, y) - r->dst.offset;
  bool dst = a < b ? t >= a && t < b : t >= a || t < b; // en el hemisferio sur el verano cruza el año
  return dst ? &r->dst : &r->std;
}

// ---- TZif ----

static uint32_t be32(const uint8_t *p) {
  return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}
static int64_t be64(const uint8_t *p) { return (int64_t)((uint64_t)be32(p) << 32 | be32(p + 4)); }

// Carga `z` desde los `size` bytes de un TZif. Todo se valida antes de usarse: el archivo puede ser cualquier cosa.
static bool parse_tzif(struct zone *z, const uint8_t *p, size_t size) {
  constexpr size_t HEAD = 44;
  const uint8_t *end = p + size;
  size_t width = 4;
  size_t isut, isstd, leapcnt, timecnt, typecnt, charcnt;
  for (;;) {
    if ((size_t)(end - p) < HEAD || memcmp(p, "TZif", 4) != 0)
      return false;
    char version = (char)p[4];
    isut = be32(p + 20), isstd = be32(p + 24), leapcnt = be32(p + 28);
    timecnt = be32(p + 32), typecnt = be32(p + 36), charcnt = be32(p + 40);
    p += HEAD;
    if (isut > MAX_TYPES || isstd > MAX_TYPES || leapcnt > ZONE_FILE_MAX || timecnt > ZONE_FILE_MAX ||
        typecnt == 0 || typecnt > MAX_TYPES || charcnt == 0 || charcnt > ZONE_FILE_MAX)
      return false;
    size_t body = timecnt * (width + 1) + typecnt * 6 + charcnt + leapcnt * (width + 4) + isstd + isut;
    if ((size_t)(end - p) < body)
      return false;
    if (version == '\0' || width == 8)
      break;
    p += body; // la parte de 32 bits de un archivo versión 2+: se saltea
    width = 8;
  }
  const uint8_t *times = p, *kinds = times + timecnt * width, *types = kinds + timecnt;
  const char *chars = (const char *)types + typecnt * 6;
  if (chars[charcnt - 1] != '\0')
    return false;
  for (size_t i = 0; i < typecnt; i++) {
    const uint8_t *t = types + i * 6;
    if (t[5] >= charcnt)
      return false;
    const char *name = chars + t[5];
    z->type[i] = (struct type){.offset = (int32_t)be32(t), .dst = t[4] != 0, .name = intern(name, strlen(name))};
    if (z->type[i].offset < -167 * 3600 || z->type[i].offset > 167 * 3600)
      return false;
  }
  z->types = (int)typecnt;
  z->at = malloc(timecnt * sizeof *z->at + 1);
  z->kind = malloc(timecnt + 1);
  if (z->at == nullptr || z->kind == nullptr)
    return false;
  for (size_t i = 0; i < timecnt; i++) {
    z->at[i] = width == 8 ? be64(times + i * 8) : (int32_t)be32(times + i * 4);
    z->kind[i] = kinds[i];
    if (kinds[i] >= typecnt || (i > 0 && z->at[i] <= z->at[i - 1]))
      return false;
  }
  z->n = timecnt;
  if (width == 8) { // \n regla \n
    const char *foot = chars + charcnt + leapcnt * 12 + isstd + isut;
    size_t left = (size_t)((const char *)end - foot);
    const char *nl = left > 1 && *foot == '\n' ? memchr(foot + 1, '\n', left - 1) : nullptr;
    char text[128];
    if (nl != nullptr && nl > foot + 1 && (size_t)(nl - foot) < sizeof text) {
      memcpy(text, foot + 1, (size_t)(nl - foot) - 1);
      text[nl - foot - 1] = '\0';
      z->rule = parse_rule(text);
    }
  }
  return true;
}

static bool load_file(struct zone *z, const char *path) {
  int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
  if (fd < 0)
    return false;
  struct stat st;
  bool ok = false;
  if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0 && st.st_size <= ZONE_FILE_MAX) {
    size_t size = (size_t)st.st_size, got = 0;
    uint8_t *buf = malloc(size);
    while (buf != nullptr && got < size) {
      ssize_t n = read(fd, buf + got, size - got);
      if (n < 0 && errno == EINTR)
        continue;
      if (n <= 0)
        break;
      got += (size_t)n;
    }
    ok = buf != nullptr && got == size && parse_tzif(z, buf, size);
    free(buf);
    z->dev = st.st_dev;
    z->ino = st.st_ino;
    z->mtime = st.st_mtim;
  }
  close(fd);
  return ok;
}

static void drop(struct zone *z) {
  free(z->at);
  free(z->kind);
  z->at = nullptr;
  z->kind = nullptr;
  z->n = 0;
  z->types = 0;
  z->rule = (struct rule){};
}

static void load(struct zone *z, const char *tz) {
  constexpr char DIR[] = "/usr/share/zoneinfo/";
  if (tz == nullptr) {
    if (load_file(z, "/etc/localtime"))
      return;
  } else {
    const char *name = *tz == ':' ? tz + 1 : tz;
    // En un programa setuid, TZ es de otro usuario: no elige qué archivo se abre fuera de zoneinfo.
    bool safe = *name != '/' && strstr(name, "..") == nullptr;
    char path[PATH_MAX];
    if (*name == '/' && getauxval(AT_SECURE) == 0) {
      if (load_file(z, name))
        return;
    } else if (*name != '\0' && safe && strlen(name) < sizeof path - sizeof DIR) {
      memcpy(path, DIR, sizeof DIR - 1);
      strcpy(path + sizeof DIR - 1, name);
      if (load_file(z, path))
        return;
    }
    drop(z);
    if (*tz != ':' && (z->rule = parse_rule(tz)).valid)
      return;
  }
  drop(z);
  z->rule = (struct rule){.valid = true, .std = {.name = utc_name}};
}

static const struct type *type_at(const struct zone *z, int64_t t) {
  if (z->n == 0 || t < z->at[0]) {
    if (z->n == 0 && z->rule.valid)
      return rule_type(&z->rule, t);
    return &z->type[0]; // antes de la primera transición: el tipo 0 (RFC 9636 §3.2)
  }
  if (t >= z->at[z->n - 1])
    return z->rule.valid ? rule_type(&z->rule, t) : &z->type[z->kind[z->n - 1]];
  size_t lo = 0, hi = z->n - 1;
  while (hi - lo > 1) {
    size_t mid = lo + (hi - lo) / 2;
    if (t >= z->at[mid])
      lo = mid;
    else
      hi = mid;
  }
  return &z->type[z->kind[lo]];
}

// Con el lock tomado: relee la zona si cambió, y deja tzname, timezone y daylight.
static void refresh(bool only_if_unloaded) {
  if (zone.loaded && only_if_unloaded)
    return;
  const char *tz = getenv("TZ");
  if (zone.loaded) {
    struct stat st;
    if (tz != nullptr ? zone.key != nullptr && strcmp(tz, zone.key) == 0
                      : zone.key == nullptr && stat("/etc/localtime", &st) == 0 && st.st_dev == zone.dev &&
                            st.st_ino == zone.ino && st.st_mtim.tv_sec == zone.mtime.tv_sec &&
                            st.st_mtim.tv_nsec == zone.mtime.tv_nsec)
      return;
  }
  drop(&zone);
  free(zone.key);
  zone.key = tz != nullptr ? strdup(tz) : nullptr;
  zone.dev = 0;
  zone.ino = 0;
  load(&zone, tz);
  zone.loaded = true;

  // Lo de POSIX describe una sola regla: la vigente. Con regla, es ella; sin regla, los últimos tipos usados.
  const struct type *std = nullptr, *dst = nullptr;
  if (zone.rule.valid) {
    std = &zone.rule.std;
    dst = zone.rule.has_dst ? &zone.rule.dst : nullptr;
  }
  for (size_t i = zone.n; i-- > 0 && (std == nullptr || dst == nullptr);) {
    const struct type *t = &zone.type[zone.kind[i]];
    if (t->dst && dst == nullptr)
      dst = t;
    else if (!t->dst && std == nullptr)
      std = t;
  }
  if (std == nullptr)
    std = &zone.type[0];
  timezone = -(long)std->offset;
  daylight = dst != nullptr;
  tzname[0] = (char *)std->name;
  tzname[1] = (char *)(dst != nullptr ? dst : std)->name;
}

void tzset(void) {
  int saved = errno;
  mtx_lock(&lock);
  refresh(false);
  mtx_unlock(&lock);
  errno = saved;
}

static struct tm *local(const time_t *t, struct tm *out, bool only_if_unloaded) {
  int saved = errno;
  mtx_lock(&lock);
  refresh(only_if_unloaded);
  bool ok = fill_tm(*t, type_at(&zone, *t), out);
  mtx_unlock(&lock);
  errno = ok ? saved : EOVERFLOW;
  return ok ? out : nullptr;
}

static struct tm shared; // lo que devuelven localtime y gmtime: una sola por proceso, como dice C

struct tm *localtime_r(const time_t *restrict t, struct tm *restrict out) { return local(t, out, true); }
struct tm *localtime(const time_t *t) { return local(t, &shared, false); }

struct tm *gmtime_r(const time_t *restrict t, struct tm *restrict out) {
  static const struct type utc = {.name = utc_name};
  if (fill_tm(*t, &utc, out))
    return out;
  errno = EOVERFLOW;
  return nullptr;
}
struct tm *gmtime(const time_t *t) { return gmtime_r(t, &shared); }

char *ctime_r(const time_t *t, char *buf) {
  struct tm tm;
  return localtime_r(t, &tm) == nullptr ? nullptr : asctime_r(&tm, buf);
}
char *ctime(const time_t *t) {
  struct tm *tm = localtime(t);
  return tm == nullptr ? nullptr : asctime(tm);
}

// Los segundos desde 1970 de una fecha, como si fuera UTC. Los campos pueden estar fuera de rango (C: se normalizan).
// No desborda: cada campo es un int.
static int64_t seconds_of(const struct tm *tm) {
  int64_t mon = tm->tm_mon, y = INT64_C(1900) + tm->tm_year + floor_div(mon, 12);
  mon -= floor_div(mon, 12) * 12;
  int64_t days = year_start(y) + month_start[leap(y)][mon] + tm->tm_mday - 1;
  return days * DAY + tm->tm_hour * INT64_C(3600) + tm->tm_min * INT64_C(60) + tm->tm_sec;
}

time_t timegm(struct tm *tm) {
  time_t t = seconds_of(tm);
  return gmtime_r(&t, tm) == nullptr ? -1 : t;
}

time_t mktime(struct tm *tm) {
  int saved = errno;
  int64_t want = seconds_of(tm);
  int isdst = tm->tm_isdst;
  mtx_lock(&lock);
  refresh(false);
  // La hora local `want` cae en t = want - desfase. Los desfases posibles son los de un día antes y un día después: si
  // son distintos hay un cambio cerca, y puede haber dos respuestas (la hora que se repite) o ninguna (la que no existe).
  const struct type *near[2] = {type_at(&zone, want - 2 * DAY), type_at(&zone, want + 2 * DAY)};
  int64_t t = want - near[0]->offset; // la que no existe: con el desfase de antes del cambio
  bool found = false, matches = false;
  for (int i = 0; i < 2 && !matches; i++) {
    int64_t c = want - near[i]->offset;
    const struct type *z = type_at(&zone, c);
    if (z->offset != near[i]->offset || (found && isdst < 0))
      continue;
    t = c;
    found = true;
    matches = isdst < 0 || z->dst == (isdst > 0);
  }
  if (isdst >= 0 && !matches) {
    // Pidió horario de verano en invierno (o al revés): esa hora con el otro desfase de esta zona, el más cercano.
    for (int64_t d = 7; d <= 371 && !matches; d += 7)
      for (int s = -1; s <= 1 && !matches; s += 2) {
        const struct type *z = type_at(&zone, want + s * d * DAY);
        if (z->dst == (isdst > 0)) {
          t = want - z->offset;
          matches = true;
        }
      }
  }
  struct tm out;
  bool ok = fill_tm(t, type_at(&zone, t), &out);
  mtx_unlock(&lock);
  if (!ok) {
    errno = EOVERFLOW;
    return -1;
  }
  *tm = out;
  errno = saved;
  return t;
}
