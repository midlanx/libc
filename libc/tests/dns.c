// getaddrinfo y getnameinfo contra un servidor de DNS falso, sin tocar la red ni la máquina: el proceso entra en
// namespaces propios (usuario, red y montajes), pone sus /etc/hosts y /etc/resolv.conf, y contesta él mismo en
// 127.0.0.1:53 y 127.0.0.2:53. Sale con 77 si el sistema no deja crear esos namespaces.

#include <arpa/inet.h>
#include <fcntl.h>
#include <linux/sched.h>
#include <linux/sockios.h>
#include <net/if.h>
#include <netdb.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <threads.h>
#include <time.h>
#include <unistd.h>

#include "check.h"

static bool write_file(const char *path, const char *text) {
  int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  bool ok = fd >= 0 && write(fd, text, strlen(text)) == (ssize_t)strlen(text);
  close(fd);
  return ok;
}

// ---- el servidor ----

struct reply {
  uint8_t b[2048];
  size_t n;
  int answers;
};
static void bytes(struct reply *r, const void *p, size_t n) {
  memcpy(r->b + r->n, p, n);
  r->n += n;
}
static void u16(struct reply *r, unsigned v) { bytes(r, (uint8_t[]){(uint8_t)(v >> 8), (uint8_t)v}, 2); }
static void name(struct reply *r, const char *s) {
  while (*s != '\0') {
    size_t n = strcspn(s, ".");
    bytes(r, &(uint8_t){(uint8_t)n}, 1);
    bytes(r, s, n);
    s += n + (s[n] == '.');
  }
  bytes(r, "", 1);
}
static void record(struct reply *r, const char *owner, int type, const void *data, size_t n) {
  if (owner == nullptr)
    u16(r, 0xc00c); // comprimido: el nombre de la pregunta
  else
    name(r, owner);
  u16(r, (unsigned)type);
  u16(r, 1);
  bytes(r, (uint8_t[4]){0, 0, 0, 60}, 4);
  if (type == 5 || type == 12) { // un nombre
    size_t at = r->n;
    u16(r, 0);
    name(r, data);
    r->b[at] = 0;
    r->b[at + 1] = (uint8_t)(r->n - at - 2);
  } else {
    u16(r, (unsigned)n);
    bytes(r, data, n);
  }
  r->answers++;
}

static atomic_int asked[3], tcp_asked;

// Arma la respuesta a `q`. false: no contesta. `tcp`: por TCP va entera.
static bool respond(const uint8_t *q, size_t n, struct reply *r, bool tcp, int server) {
  char who[256];
  size_t at = 12, w = 0;
  while (q[at] != 0) {
    for (int i = 1; i <= q[at]; i++)
      who[w++] = (char)q[at + (size_t)i];
    who[w++] = '.';
    at += q[at] + 1u;
  }
  who[w > 0 ? w - 1 : 0] = '\0';
  int type = q[at + 2];
  *r = (struct reply){};
  bytes(r, q, at + 5);
  (void)n;
  r->b[2] = 0x81;
  r->b[3] = 0x80;
#define IS(x) (strcasecmp(who, x) == 0)
  if (IS("simple.test")) {
    if (type == 1)
      record(r, nullptr, 1, (uint8_t[]){192, 0, 2, 7}, 4);
    else
      record(r, nullptr, 28, (uint8_t[16]){0x20, 1, 0xd, 0xb8, [15] = 7}, 16);
  } else if (IS("solo4.test")) {
    if (type == 1)
      record(r, nullptr, 1, (uint8_t[]){192, 0, 2, 4}, 4);
  } else if (IS("alias.test")) { // dos CNAME, al revés, y un registro de otro nombre que no tiene que entrar
    if (type == 1) {
      record(r, "intruso.test", 1, (uint8_t[]){6, 6, 6, 6}, 4);
      record(r, "medio.test", 5, "final.test", 0);
      record(r, nullptr, 5, "medio.test", 0);
      record(r, "final.test", 1, (uint8_t[]){192, 0, 2, 9}, 4);
    }
  } else if (IS("grande.test")) { // no entra en UDP
    if (type == 1 && !tcp)
      r->b[2] |= 2;
    else if (type == 1)
      for (int i = 0; i < 40; i++)
        record(r, nullptr, 1, (uint8_t[]){198, 51, 100, (uint8_t)i}, 4);
  } else if (IS("segundo.test")) { // el primer servidor falla
    if (server == 1)
      r->b[3] |= 2;
    else if (type == 1)
      record(r, nullptr, 1, (uint8_t[]){192, 0, 2, 22}, 4);
  } else if (IS("cojo.test") || IS("medio-mudo.test")) { // contesta A y falla, o calla, con AAAA
    if (type == 1)
      record(r, nullptr, 1, (uint8_t[]){192, 0, 2, 44}, 4);
    else if (IS("cojo.test"))
      r->b[3] |= 2;
    else
      return false;
  } else if (IS("mudo.test")) {
    return false;
  } else if (IS("roto.test")) { // un nombre comprimido que se apunta a sí mismo
    u16(r, 0xc000 | (unsigned)r->n);
    u16(r, 1);
    u16(r, 1);
    bytes(r, (uint8_t[6]){0, 0, 0, 0, 0, 4}, 6);
    bytes(r, "abcd", 4);
    r->answers = 1;
  } else if (IS("corto.midland.test")) { // sólo con el dominio de búsqueda
    if (type == 1)
      record(r, nullptr, 1, (uint8_t[]){192, 0, 2, 33}, 4);
  } else if (IS("7.2.0.192.in-addr.arpa")) {
    record(r, nullptr, 12, "simple.test", 0);
  } else if (IS("8.2.0.192.in-addr.arpa")) { // un nombre con caracteres que no son de una máquina
    record(r, nullptr, 12, "malo\n/x", 0);
  } else if (strstr(who, "ip6.arpa") != nullptr) {
    record(r, nullptr, 12, "seis.test", 0);
  } else {
    r->b[3] |= 3; // no existe
  }
  r->b[7] = (uint8_t)r->answers;
  return true;
}

static int bound(int type, int server) {
  int fd = socket(AF_INET, type | SOCK_CLOEXEC, 0);
  struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(53),
                          .sin_addr.s_addr = htonl(INADDR_LOOPBACK + (unsigned)server - 1)};
  CHECK(bind(fd, (struct sockaddr *)&a, sizeof a) == 0);
  return fd;
}

struct server {
  int number, udp, tcp;
};
static int serve_udp(void *arg) {
  const struct server *s = arg;
  for (;;) {
    uint8_t q[512];
    static thread_local struct reply r;
    struct sockaddr_in from;
    socklen_t len = sizeof from;
    ssize_t n = recvfrom(s->udp, q, sizeof q, 0, (struct sockaddr *)&from, &len);
    if (n < 12)
      continue;
    asked[s->number]++;
    if (!respond(q, (size_t)n, &r, false, s->number))
      continue;
    // Antes de la buena, una falsa con otro identificador: no tiene que contar.
    struct reply fake = r;
    fake.b[0] ^= 0x55;
    if (fake.n > 4)
      fake.b[fake.n - 1] ^= 0xff;
    sendto(s->udp, fake.b, fake.n, 0, (struct sockaddr *)&from, len);
    sendto(s->udp, r.b, r.n, 0, (struct sockaddr *)&from, len);
  }
}
static int serve_tcp(void *arg) {
  const struct server *s = arg;
  for (;;) {
    int c = accept(s->tcp, nullptr, nullptr);
    uint8_t q[512];
    static struct reply r;
    ssize_t n = recv(c, q, sizeof q, 0);
    tcp_asked++;
    if (n > 14 && respond(q + 2, (size_t)n - 2, &r, true, s->number)) {
      // En dos partes: la respuesta de TCP no llega entera de una vez.
      send(c, (uint8_t[]){(uint8_t)(r.n >> 8), (uint8_t)r.n}, 2, 0);
      send(c, r.b, 20, 0);
      thrd_sleep(&(struct timespec){.tv_nsec = 5'000'000}, nullptr);
      send(c, r.b + 20, r.n - 20, 0);
    }
    close(c);
  }
}

// ---- las pruebas ----

// Las direcciones separadas por espacios, o el error.
static const char *lookup(const char *host, int family, int flags) {
  static char out[1024];
  struct addrinfo *r, h = {.ai_family = family, .ai_socktype = SOCK_STREAM, .ai_flags = flags};
  int err = getaddrinfo(host, nullptr, &h, &r);
  if (err != 0)
    return gai_strerror(err);
  size_t n = 0;
  out[0] = '\0';
  if (r->ai_canonname != nullptr)
    n = (size_t)snprintf(out, sizeof out, "[%s] ", r->ai_canonname);
  for (const struct addrinfo *a = r; a != nullptr; a = a->ai_next) {
    char text[64];
    getnameinfo(a->ai_addr, a->ai_addrlen, text, sizeof text, nullptr, 0, NI_NUMERICHOST);
    n += (size_t)snprintf(out + n, sizeof out - n, "%s%s", a == r ? "" : " ", text);
  }
  freeaddrinfo(r);
  return out;
}
static void expect(const char *host, int family, int flags, const char *want) {
  const char *got = lookup(host, family, flags);
  if (strcmp(got, want) != 0) {
    printf("FALLA %s: dio \"%s\", esperaba \"%s\"\n", host, got, want);
    fails++;
  }
}

static int parallel(void *) {
  int bad = 0;
  for (int i = 0; i < 50; i++) {
    struct addrinfo *r, h = {.ai_family = AF_INET, .ai_socktype = SOCK_STREAM};
    if (getaddrinfo("simple.test", nullptr, &h, &r) != 0) {
      bad++;
      continue;
    }
    bad += ((struct sockaddr_in *)r->ai_addr)->sin_addr.s_addr != htonl(0xc0000207);
    freeaddrinfo(r);
  }
  return bad;
}

int main(void) {
  unsigned uid = getuid(), gid = getgid();
  if (syscall(SYS_unshare, CLONE_NEWUSER | CLONE_NEWNET | CLONE_NEWNS, 0, 0, 0, 0, 0) != 0) {
    printf("SKIP: el sistema no deja crear namespaces (errno %d)\n", errno);
    return 77;
  }
  char map[64], dir[] = "/tmp/midland-dns";
  write_file("/proc/self/setgroups", "deny");
  snprintf(map, sizeof map, "0 %u 1", uid);
  CHECK(write_file("/proc/self/uid_map", map));
  snprintf(map, sizeof map, "0 %u 1", gid);
  CHECK(write_file("/proc/self/gid_map", map));
  CHECK(mount(nullptr, "/", nullptr, MS_REC | MS_PRIVATE, nullptr) == 0);
  CHECK(mount("tmpfs", "/tmp", "tmpfs", 0, nullptr) == 0 && mkdir(dir, 0700) == 0 && chdir(dir) == 0);
  CHECK(write_file("hosts", "# comentario\n127.0.0.1 localhost\n10.0.0.1 maquina.local maquina # otro\n"
                            "10.0.0.2 maquina\nfd00::5 maquina6\n"));
  CHECK(write_file("resolv.conf", "; comentario\nsearch midland.test otro.test\nnameserver 127.0.0.1\n"
                                  "nameserver 127.0.0.2\noptions timeout:1 attempts:1\n"));
  // resolv.conf suele ser un enlace a /run: se monta sobre a donde apunta.
  char real[1024];
  const char *resolv = realpath("/etc/resolv.conf", real);
  if (resolv == nullptr || mount("resolv.conf", resolv, nullptr, MS_BIND, nullptr) != 0 ||
      mount("hosts", "/etc/hosts", nullptr, MS_BIND, nullptr) != 0) {
    printf("SKIP: no se pudo montar sobre /etc/resolv.conf o /etc/hosts (errno %d)\n", errno);
    return 77;
  }
  struct ifreq lo = {.ifr_name = "lo", .ifr_flags = IFF_UP};
  int fd = socket(AF_INET, SOCK_DGRAM, 0);
  CHECK(ioctl(fd, SIOCSIFFLAGS, &lo) == 0);
  close(fd);
  static struct server servers[2];
  for (int i = 0; i < 2; i++) {
    servers[i] = (struct server){.number = i + 1, .udp = bound(SOCK_DGRAM, i + 1), .tcp = bound(SOCK_STREAM, i + 1)};
    CHECK(listen(servers[i].tcp, 4) == 0);
    thrd_t t;
    CHECK(thrd_create(&t, serve_udp, &servers[i]) == thrd_success && thrd_create(&t, serve_tcp, &servers[i]) == thrd_success);
  }
  if (fails != 0)
    return 1;

  expect("simple.test", AF_INET, 0, "192.0.2.7");
  expect("simple.test", AF_INET6, 0, "2001:db8::7");
  expect("SIMPLE.Test.", AF_INET, 0, "192.0.2.7");
  expect("simple.test", AF_UNSPEC, 0, "2001:db8::7 192.0.2.7"); // sin ruta a ninguna: por precedencia
  expect("simple.test", AF_UNSPEC, AI_ADDRCONFIG, "Name or service not known"); // sólo hay loopback
  expect("solo4.test", AF_INET6, 0, "Name or service not known");
  expect("solo4.test", AF_INET6, AI_V4MAPPED, "::ffff:192.0.2.4");
  expect("alias.test", AF_INET, AI_CANONNAME, "[final.test] 192.0.2.9");
  CHECK(tcp_asked == 0);
  const char *big = lookup("grande.test", AF_INET, 0);
  int n = 1;
  for (const char *p = big; *p != '\0'; p++)
    n += *p == ' ';
  CHECK(n == 40 && tcp_asked >= 1);
  expect("segundo.test", AF_INET, 0, "192.0.2.22");
  expect("cojo.test", AF_UNSPEC, 0, "192.0.2.44");
  expect("cojo.test", AF_INET6, 0, "Temporary failure in name resolution");
  expect("medio-mudo.test", AF_UNSPEC, 0, "192.0.2.44");
  expect("no-existe.test", AF_UNSPEC, 0, "Name or service not known");
  expect("roto.test", AF_INET, 0, "Temporary failure in name resolution");
  // Los dominios de búsqueda: sin puntos, primero con ellos; con el punto final, nunca.
  expect("corto", AF_INET, 0, "192.0.2.33");
  expect("corto.", AF_INET, 0, "Name or service not known");
  // El que no contesta: un segundo por servidor.
  struct timespec a, b;
  clock_gettime(CLOCK_MONOTONIC, &a);
  expect("mudo.test", AF_INET, 0, "Temporary failure in name resolution");
  clock_gettime(CLOCK_MONOTONIC, &b);
  CHECK(b.tv_sec - a.tv_sec >= 1 && b.tv_sec - a.tv_sec <= 4);
  // Nombres inválidos: no sale ninguna pregunta.
  int before = asked[1];
  expect("a..b", AF_INET, 0, "Name or service not known");
  expect("una-etiqueta-de-mas-de-sesenta-y-tres-caracteres-que-no-entra-en-el-dns.test", AF_INET, 0, "Name or service not known");
  // /etc/hosts va primero y tampoco pregunta.
  expect("maquina", AF_INET, AI_CANONNAME, "[maquina.local] 10.0.0.1 10.0.0.2");
  expect("Maquina6", AF_UNSPEC, 0, "fd00::5");
  expect("x.localhost", AF_INET, 0, "127.0.0.1");
  CHECK(asked[1] == before);

  // De dirección a nombre.
  struct sockaddr_in in = {.sin_family = AF_INET};
  char host[NI_MAXHOST];
#define NAME(text, flags) \
  (inet_pton(AF_INET, text, &in.sin_addr), getnameinfo((struct sockaddr *)&in, sizeof in, host, sizeof host, nullptr, 0, flags))
  CHECK(NAME("192.0.2.7", 0) == 0 && strcmp(host, "simple.test") == 0);
  CHECK(NAME("10.0.0.1", 0) == 0 && strcmp(host, "maquina.local") == 0);
  CHECK(NAME("192.0.2.99", 0) == 0 && strcmp(host, "192.0.2.99") == 0);
  CHECK(NAME("192.0.2.99", NI_NAMEREQD) == EAI_NONAME);
  CHECK(NAME("192.0.2.8", 0) == 0 && strcmp(host, "192.0.2.8") == 0); // el nombre con '\n' no llega
  struct sockaddr_in6 in6 = {.sin6_family = AF_INET6};
  inet_pton(AF_INET6, "2001:db8::7", &in6.sin6_addr);
  CHECK(getnameinfo((struct sockaddr *)&in6, sizeof in6, host, sizeof host, nullptr, 0, 0) == 0 && strcmp(host, "seis.test") == 0);

  thrd_t th[4];
  for (int i = 0; i < 4; i++)
    CHECK(thrd_create(&th[i], parallel, nullptr) == thrd_success);
  for (int i = 0; i < 4; i++) {
    int bad = -1;
    CHECK(thrd_join(th[i], &bad) == thrd_success && bad == 0);
  }
  FINISH("dns");
}
