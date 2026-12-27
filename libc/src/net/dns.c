// Un cliente de DNS (RFC 1035) que le pregunta a los servidores de /etc/resolv.conf: recursión pedida, UDP, y TCP si la
// respuesta no entra. No guarda nada ni valida DNSSEC: eso es de un servidor local (systemd-resolved, unbound).
//
// Contra respuestas falsas: un socket nuevo por intento (puerto al azar, lo elige el kernel), conectado (sólo se
// escucha al servidor), identificador de getrandom, y la pregunta repetida en la respuesta tiene que ser la misma.
//
// Los nombres no se traducen de Unicode (IDNA): eso es de quien llama.

#include "net/dns.h"

#include <arpa/inet.h>
#include <errno.h>
#include <net/if.h>
#include <netdb.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "internal/text_file.h"

enum {
  HEADER = 12, SERVERS_MAX = 3, SEARCH_MAX = 6, PORT = 53, UDP_MAX = 4096, TCP_MAX = 65535,
  RCODE_OK = 0, RCODE_NXDOMAIN = 3, CLASS_IN = 1,
};

struct config {
  int servers;
  struct sockaddr_storage server[SERVERS_MAX];
  int searches;
  char search[SEARCH_MAX][DNS_NAME_MAX];
  int ndots, timeout, attempts;
};

static void set_option(struct config *c, const char *w) {
  static const struct { const char *name; int min, max; size_t at; } options[] = {
      {"ndots:", 0, 15, offsetof(struct config, ndots)},
      {"timeout:", 1, 30, offsetof(struct config, timeout)},
      {"attempts:", 1, 5, offsetof(struct config, attempts)},
  };
  for (size_t i = 0; i < sizeof options / sizeof options[0]; i++) {
    size_t n = strlen(options[i].name);
    if (strncmp(w, options[i].name, n) != 0)
      continue;
    long v = strtol(w + n, nullptr, 10);
    *(int *)(void *)((char *)c + options[i].at) =
        (int)(v < options[i].min ? options[i].min : v > options[i].max ? options[i].max : v);
  }
}

static bool add_server(struct config *c, char *text) {
  struct sockaddr_storage *s = &c->server[c->servers];
  *s = (struct sockaddr_storage){};
  struct sockaddr_in *in = (struct sockaddr_in *)s;
  struct sockaddr_in6 *in6 = (struct sockaddr_in6 *)s;
  char *scope = strchr(text, '%');
  if (scope != nullptr)
    *scope++ = '\0';
  if (inet_pton(AF_INET, text, &in->sin_addr) == 1) {
    in->sin_family = AF_INET;
    in->sin_port = htons(PORT);
  } else if (inet_pton(AF_INET6, text, &in6->sin6_addr) == 1) {
    in6->sin6_family = AF_INET6;
    in6->sin6_port = htons(PORT);
    if (scope != nullptr)
      in6->sin6_scope_id = if_nametoindex(scope);
  } else {
    return false;
  }
  c->servers++;
  return true;
}

static void read_config(struct config *c) {
  *c = (struct config){.ndots = 1, .timeout = 5, .attempts = 2};
  FILE *f = midland_open_text("/etc/resolv.conf");
  char line[MIDLAND_LINE_MAX];
  while (f != nullptr && midland_next_line(f, line) != nullptr) {
    char *p = line, *key = line[0] == ';' ? nullptr : midland_next_word(&p), *w;
    if (key == nullptr)
      continue;
    if (strcmp(key, "nameserver") == 0) {
      if (c->servers < SERVERS_MAX && (w = midland_next_word(&p)) != nullptr)
        add_server(c, w);
    } else if (strcmp(key, "search") == 0 || strcmp(key, "domain") == 0) {
      c->searches = 0; // vale la última línea
      while (c->searches < SEARCH_MAX && (w = midland_next_word(&p)) != nullptr)
        if (strlen(w) < DNS_NAME_MAX && strcmp(w, ".") != 0)
          strcpy(c->search[c->searches++], w);
    } else if (strcmp(key, "options") == 0) {
      while ((w = midland_next_word(&p)) != nullptr)
        set_option(c, w);
    }
  }
  if (f != nullptr)
    fclose(f);
  if (c->servers == 0) // sin servidores, uno en esta máquina (resolv.conf(5))
    add_server(c, (char[]){"127.0.0.1"});
}

// ---- el formato ----

static unsigned get16(const uint8_t *p) { return (unsigned)p[0] << 8 | p[1]; }
static uint8_t *put16(uint8_t *p, unsigned v) {
  p[0] = (uint8_t)(v >> 8);
  p[1] = (uint8_t)v;
  return p + 2;
}

// "a.b" → 1a1b0. Devuelve el largo, o 0 si no es un nombre válido.
static size_t encode_name(const char *name, uint8_t out[static 256]) {
  size_t at = 0;
  while (*name != '\0') {
    size_t n = strcspn(name, ".");
    if (n == 0 || n > 63 || at + n + 2 > 255)
      return 0;
    out[at++] = (uint8_t)n;
    memcpy(out + at, name, n);
    at += n;
    name += n + (name[n] == '.');
  }
  if (at == 0)
    return 0;
  out[at++] = 0;
  return at;
}

// Lee el nombre en *at (con compresión) y deja *at después de él. Un nombre con caracteres que no son de una máquina
// (control, espacio, '/', no ASCII) se rechaza: el DNS de otro no decide qué texto llega al programa.
static bool decode_name(const uint8_t *msg, size_t size, size_t *at, char out[static DNS_NAME_MAX]) {
  size_t p = *at, n = 0;
  bool jumped = false;
  for (int hops = 0; hops < 128; hops++) {
    if (p >= size)
      return false;
    unsigned len = msg[p];
    if ((len & 0xc0) == 0xc0) {
      if (p + 1 >= size)
        return false;
      if (!jumped)
        *at = p + 2;
      jumped = true;
      p = get16(msg + p) & 0x3fff;
      continue;
    }
    if (len > 63 || p + 1 + len > size)
      return false;
    p++;
    if (len == 0) {
      if (!jumped)
        *at = p;
      out[n] = '\0';
      return true;
    }
    if (n + len + 2 > DNS_NAME_MAX)
      return false;
    if (n > 0)
      out[n++] = '.';
    for (unsigned i = 0; i < len; i++) {
      uint8_t c = msg[p + i];
      if (c <= ' ' || c >= 0x7f || c == '/' || c == '\\' || c == '.')
        return false;
      out[n++] = (char)c;
    }
    p += len;
  }
  return false;
}

struct query {
  uint8_t msg[HEADER + 256 + 4];
  size_t size;
  bool done;
};

static bool build(struct query *q, const char *name, int type) {
  uint16_t id;
  if (getrandom(&id, sizeof id, 0) != sizeof id)
    return false;
  memset(q->msg, 0, HEADER);
  memcpy(q->msg, &id, 2);
  q->msg[2] = 1; // recursión
  q->msg[5] = 1; // una pregunta
  size_t n = encode_name(name, q->msg + HEADER);
  if (n == 0)
    return false;
  put16(put16(q->msg + HEADER + n, (unsigned)type), CLASS_IN);
  q->size = HEADER + n + 4;
  q->done = false;
  return true;
}

// ¿Es la respuesta a esta pregunta? El nombre se compara sin mayúsculas: hay servidores que lo cambian.
static bool answers(const struct query *q, const uint8_t *msg, size_t size) {
  const char *name = (const char *)q->msg + HEADER;
  return size >= q->size && msg[0] == q->msg[0] && msg[1] == q->msg[1] && (msg[2] & 0xf8) == 0x80 &&
         get16(msg + 4) == 1 && strncasecmp((const char *)msg + HEADER, name, strlen(name) + 1) == 0 &&
         memcmp(msg + q->size - 4, q->msg + q->size - 4, 4) == 0;
}

// Suma a `out` los registros de la respuesta. Un CNAME cambia el nombre que se busca; los que no son de ese nombre no
// cuentan. false si está mal formada.
static bool collect(const struct query *q, const uint8_t *msg, size_t size, struct dns_result *out) {
  int type = (int)get16(q->msg + q->size - 4);
  size_t at = HEADER;
  char want[DNS_NAME_MAX], owner[DNS_NAME_MAX];
  if (!decode_name(msg, size, &at, want))
    return false;
  size_t start = at + 4;
  // Los CNAME suelen venir en orden, pero no es obligatorio: se repasa hasta que el nombre deja de cambiar.
  unsigned count = get16(msg + 6);
  for (int pass = 0; pass < 16; pass++) {
    bool moved = false;
    at = start;
    for (unsigned i = 0; i < count; i++) {
      if (!decode_name(msg, size, &at, owner) || at + 10 > size)
        return false;
      unsigned rtype = get16(msg + at), rclass = get16(msg + at + 2), len = get16(msg + at + 8);
      at += 10;
      if (at + len > size)
        return false;
      size_t data = at;
      at += len;
      if (rtype == DNS_CNAME && rclass == CLASS_IN && strcasecmp(owner, want) == 0) {
        if (!decode_name(msg, size, &data, want))
          return false;
        moved = true;
      }
    }
    if (!moved)
      break;
  }
  strcpy(out->canon, want);
  at = start;
  for (unsigned i = 0; i < count; i++) {
    decode_name(msg, size, &at, owner);
    unsigned rtype = get16(msg + at), rclass = get16(msg + at + 2), len = get16(msg + at + 8);
    size_t data = at + 10;
    at = data + len;
    if ((int)rtype != type || rclass != CLASS_IN || strcasecmp(owner, want) != 0 || out->n == DNS_ANSWERS_MAX)
      continue;
    struct dns_answer *a = &out->answer[out->n];
    *a = (struct dns_answer){.type = type};
    if (type == DNS_PTR ? decode_name(msg, size, &data, a->name) : len == (type == DNS_A ? 4 : 16)) {
      if (type != DNS_PTR)
        memcpy(a->addr, msg + data, len);
      out->n++;
    }
  }
  return true;
}

// ---- hablar con un servidor ----

static int64_t now_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec * INT64_C(1000) + t.tv_nsec / 1'000'000;
}

static bool wait_for(int fd, short what, int64_t deadline) {
  for (;;) {
    int64_t left = deadline - now_ms();
    if (left <= 0)
      return false;
    struct pollfd p = {.fd = fd, .events = what};
    int r = poll(&p, 1, (int)left);
    if (r > 0)
      return true;
    if (r < 0 && errno != EINTR)
      return false;
  }
}

static int dial(const struct sockaddr_storage *to, int type, int64_t deadline) {
  int fd = socket(to->ss_family, type | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  if (fd < 0)
    return -1;
  socklen_t len = to->ss_family == AF_INET ? sizeof(struct sockaddr_in) : sizeof(struct sockaddr_in6);
  if (connect(fd, (const struct sockaddr *)to, len) == 0)
    return fd;
  int err = 0;
  socklen_t errlen = sizeof(int);
  if (errno == EINPROGRESS && wait_for(fd, POLLOUT, deadline) &&
      getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &errlen) == 0 && err == 0)
    return fd;
  close(fd);
  return -1;
}

static bool move_all(int fd, uint8_t *p, size_t n, bool out, int64_t deadline) {
  while (n > 0) {
    if (!wait_for(fd, out ? POLLOUT : POLLIN, deadline))
      return false;
    ssize_t r = out ? send(fd, p, n, MSG_NOSIGNAL) : recv(fd, p, n, 0);
    if (r < 0 && (errno == EINTR || errno == EAGAIN))
      continue;
    if (r <= 0)
      return false;
    p += r;
    n -= (size_t)r;
  }
  return true;
}

// La misma pregunta por TCP: dos bytes de largo y el mensaje. Devuelve el largo de la respuesta en `buf`, o 0.
static size_t ask_tcp(const struct sockaddr_storage *server, const struct query *q, uint8_t *buf, int64_t deadline) {
  int fd = dial(server, SOCK_STREAM, deadline);
  if (fd < 0)
    return 0;
  uint8_t msg[2 + sizeof q->msg], head[2];
  memcpy(put16(msg, (unsigned)q->size), q->msg, q->size);
  size_t n = 0;
  if (move_all(fd, msg, q->size + 2, true, deadline) && move_all(fd, head, 2, false, deadline)) {
    n = get16(head);
    if (!move_all(fd, buf, n, false, deadline))
      n = 0;
  }
  close(fd);
  return n;
}

enum verdict { ANSWERED, NO_SUCH_NAME, TRY_ANOTHER, NO_MEMORY };

// Las preguntas van juntas por un solo socket. ANSWERED puede ser sin registros: el nombre existe, sin ese tipo.
static enum verdict ask(const struct sockaddr_storage *server, struct query *q, int n, int timeout_ms,
                        struct dns_result *out) {
  uint8_t *buf = malloc(TCP_MAX);
  if (buf == nullptr)
    return NO_MEMORY;
  int64_t deadline = now_ms() + timeout_ms;
  enum verdict v = TRY_ANOTHER;
  bool missing = false, failed = false;
  int fd = dial(server, SOCK_DGRAM, deadline), left = n;
  if (fd < 0)
    goto fin;
  for (int i = 0; i < n; i++) {
    q[i].done = false;
    if (send(fd, q[i].msg, q[i].size, MSG_NOSIGNAL) < 0)
      goto fin;
  }
  while (left > 0) {
    if (!wait_for(fd, POLLIN, deadline))
      goto fin;
    ssize_t got = recv(fd, buf, UDP_MAX, 0);
    if (got < 0 && (errno == EINTR || errno == EAGAIN))
      continue;
    if (got < 0) // ECONNREFUSED: ahí no hay un servidor
      goto fin;
    size_t size = (size_t)got;
    struct query *hit = nullptr;
    for (int i = 0; i < n && hit == nullptr; i++)
      if (!q[i].done && answers(&q[i], buf, size))
        hit = &q[i];
    if (hit == nullptr) // de otro intento, o falsa
      continue;
    if ((buf[2] & 2) && ((size = ask_tcp(server, hit, buf, deadline)) == 0 || !answers(hit, buf, size)))
      goto fin;
    int rcode = buf[3] & 0xf;
    if (rcode == RCODE_NXDOMAIN)
      missing = true;
    else if (rcode != RCODE_OK || !collect(hit, buf, size, out))
      failed = true; // pero la otra pregunta todavía puede servir
    hit->done = true;
    left--;
  }
  if (!failed)
    v = missing ? NO_SUCH_NAME : ANSWERED;
fin:
  // Con algo alcanza: hay servidores que contestan A y fallan, o callan, con AAAA.
  if (out->n > 0)
    v = ANSWERED;
  if (fd >= 0)
    close(fd);
  free(buf);
  return v;
}

static int ask_all(const struct config *c, const char *name, const int types[2], struct dns_result *out) {
  struct query q[2];
  int n = 0;
  for (int i = 0; i < 2; i++)
    if (types[i] != 0 && !build(&q[n++], name, types[i]))
      return EAI_NONAME;
  for (int attempt = 0; attempt < c->attempts; attempt++)
    for (int s = 0; s < c->servers; s++) {
      out->n = 0;
      switch (ask(&c->server[s], q, n, c->timeout * 1000, out)) {
      case ANSWERED: return out->n > 0 ? 0 : EAI_NONAME;
      case NO_SUCH_NAME: return EAI_NONAME;
      case NO_MEMORY: return EAI_MEMORY;
      case TRY_ANOTHER: break;
      }
    }
  return EAI_AGAIN;
}

int midland_dns_lookup(const char *name, const int types[2], bool search, struct dns_result *out) {
  struct config c;
  read_config(&c);
  size_t len = strlen(name);
  if (len == 0 || len >= DNS_NAME_MAX)
    return EAI_NONAME;
  int dots = 0;
  for (const char *p = name; *p != '\0'; p++)
    dots += *p == '.';
  if (!search || name[len - 1] == '.') // termina en punto: es el nombre completo
    return ask_all(&c, name, types, out);

  int first = EAI_NONAME;
  bool as_is_first = dots >= c.ndots;
  if (as_is_first && (first = ask_all(&c, name, types, out)) != EAI_NONAME)
    return first;
  for (int i = 0; i < c.searches; i++) {
    char full[2 * DNS_NAME_MAX];
    memcpy(full, name, len);
    full[len] = '.';
    strcpy(full + len + 1, c.search[i]);
    if (strlen(full) >= DNS_NAME_MAX)
      continue;
    int r = ask_all(&c, full, types, out);
    if (r != EAI_NONAME)
      return r;
  }
  return as_is_first ? first : ask_all(&c, name, types, out);
}
