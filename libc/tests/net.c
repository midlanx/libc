// Red sin salir de la máquina: inet_pton, inet_ntop, getsockname, getpeername, getifaddrs, if_nametoindex, y
// getaddrinfo/getnameinfo con números, localhost y servicios. El DNS está en dns.c.

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <stdlib.h>
#include <unistd.h>

#include "check.h"

static void test_text(void) {
  static const struct { const char *in, *out; } good[] = {
      {"::", "::"}, {"::1", "::1"}, {"1::", "1::"}, {"2001:DB8::1", "2001:db8::1"},
      {"2001:db8:0:0:1:0:0:1", "2001:db8::1:0:0:1"},   // dos corridas iguales: la primera
      {"2001:db8:0:1:1:1:1:1", "2001:db8:0:1:1:1:1:1"}, // un solo cero no se abrevia
      {"1:0:0:2:0:0:0:3", "1:0:0:2::3"},                // la más larga
      {"::ffff:1.2.3.4", "::ffff:1.2.3.4"}, {"64:ff9b::1.2.3.4", "64:ff9b::102:304"},
      {"1:2:3:4:5:6:7::", "1:2:3:4:5:6:7:0"}, {"0:0:0:0:0:0:0:0", "::"}, {"fe80::ffff:ffff:ffff:ffff", "fe80::ffff:ffff:ffff:ffff"},
      {"1111:2222:3333:4444:5555:6666:7777:8888", "1111:2222:3333:4444:5555:6666:7777:8888"}};
  static const char *const bad[] = {"", ":", ":::", "1", "1:", ":1", "1::2::3", "1:2:3:4:5:6:7", "1:2:3:4:5:6:7:8:9",
                                    "1:2:3:4:5:6:7:8::", "::1:2:3:4:5:6:7:8", "12345::", "g::", "::1.2.3", "::1.2.3.4.5",
                                    "::1.2.3.256", "1:2:3:4:5:6:7:1.2.3.4", "1::2:", "::1 ", "::1%lo"};
  static const char *const bad4[] = {"", "1.2.3", "1.2.3.4.5", "256.1.1.1", "1.2.3.04", "1.2.3.4 ", "1..2.3", "0x1.2.3.4", "1.2.3."};
  char text[INET6_ADDRSTRLEN];
  uint8_t b[16];
  for (size_t i = 0; i < sizeof good / sizeof good[0]; i++) {
    CHECK(inet_pton(AF_INET6, good[i].in, b) == 1 && inet_ntop(AF_INET6, b, text, sizeof text) == text);
    if (strcmp(text, good[i].out) != 0) {
      printf("FALLA %s: dio %s, esperaba %s\n", good[i].in, text, good[i].out);
      fails++;
    }
  }
  for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
    if (inet_pton(AF_INET6, bad[i], b) != 0) {
      printf("FALLA: aceptó \"%s\"\n", bad[i]);
      fails++;
    }
  for (size_t i = 0; i < sizeof bad4 / sizeof bad4[0]; i++)
    if (inet_pton(AF_INET, bad4[i], b) != 0) {
      printf("FALLA: aceptó \"%s\"\n", bad4[i]);
      fails++;
    }
  CHECK(inet_pton(AF_INET, "192.0.2.255", b) == 1 && memcmp(b, (uint8_t[]){192, 0, 2, 255}, 4) == 0);
  CHECK(inet_ntop(AF_INET, b, text, 12) == text && strcmp(text, "192.0.2.255") == 0);
  CHECK(inet_ntop(AF_INET, b, text, 11) == nullptr && errno == ENOSPC);
  CHECK(inet_pton(AF_UNIX, "x", b) == -1 && errno == EAFNOSUPPORT);
}

static void test_names(void) {
  int l = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0), c = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
  struct sockaddr_in a = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)}, mine, peer;
  socklen_t n = sizeof mine, m = sizeof peer;
  CHECK(bind(l, (struct sockaddr *)&a, sizeof a) == 0 && listen(l, 1) == 0);
  CHECK(getsockname(l, (struct sockaddr *)&a, &n) == 0 && n == sizeof a && a.sin_port != 0);
  CHECK(getpeername(l, (struct sockaddr *)&peer, &m) == -1 && errno == ENOTCONN);
  CHECK(connect(c, (struct sockaddr *)&a, sizeof a) == 0);
  m = sizeof peer;
  CHECK(getpeername(c, (struct sockaddr *)&peer, &m) == 0 && peer.sin_port == a.sin_port);
  int s = accept(l, nullptr, nullptr);
  n = sizeof mine;
  m = sizeof peer;
  CHECK(getsockname(c, (struct sockaddr *)&mine, &n) == 0 && getpeername(s, (struct sockaddr *)&peer, &m) == 0);
  CHECK(mine.sin_port == peer.sin_port);
  close(s);
  close(c);
  close(l);
}

static void test_interfaces(void) {
  struct ifaddrs *all;
  CHECK(getifaddrs(&all) == 0);
  bool packet = false, v4 = false;
  int n = 0;
  char name[IF_NAMESIZE];
  for (const struct ifaddrs *i = all; i != nullptr; i = i->ifa_next, n++) {
    CHECK(i->ifa_name[0] != '\0');
    if (i->ifa_addr == nullptr || strcmp(i->ifa_name, "lo") != 0)
      continue;
    CHECK(i->ifa_flags & IFF_LOOPBACK);
    packet |= i->ifa_addr->sa_family == AF_PACKET;
    if (i->ifa_addr->sa_family == AF_INET) {
      v4 = ((struct sockaddr_in *)i->ifa_addr)->sin_addr.s_addr == htonl(INADDR_LOOPBACK);
      CHECK(((struct sockaddr_in *)i->ifa_netmask)->sin_addr.s_addr == htonl(0xff000000));
    }
  }
  CHECK(packet && v4);
  freeifaddrs(all);
  printf("net: %d entradas de getifaddrs\n", n);
  unsigned lo = if_nametoindex("lo");
  CHECK(lo != 0 && if_indextoname(lo, name) == name && strcmp(name, "lo") == 0);
  CHECK(if_nametoindex("no-hay-tal") == 0 && if_nametoindex("un-nombre-demasiado-largo") == 0);
  CHECK(if_indextoname(999'999, name) == nullptr && errno == ENXIO);
}

static int count(const struct addrinfo *a, int family) {
  int n = 0;
  for (; a != nullptr; a = a->ai_next)
    n += a->ai_family == family;
  return n;
}

static void test_getaddrinfo(void) {
  struct addrinfo *r, h = {.ai_socktype = SOCK_STREAM};
  char host[NI_MAXHOST], serv[NI_MAXSERV];

  CHECK(getaddrinfo("192.0.2.1", "443", &h, &r) == 0);
  CHECK(r->ai_next == nullptr && r->ai_family == AF_INET && r->ai_protocol == IPPROTO_TCP);
  CHECK(r->ai_addrlen == sizeof(struct sockaddr_in) && ((struct sockaddr_in *)r->ai_addr)->sin_port == htons(443));
  CHECK(getnameinfo(r->ai_addr, r->ai_addrlen, host, sizeof host, serv, sizeof serv, NI_NUMERICHOST | NI_NUMERICSERV) == 0);
  CHECK(strcmp(host, "192.0.2.1") == 0 && strcmp(serv, "443") == 0);
  CHECK(getnameinfo(r->ai_addr, r->ai_addrlen, host, 5, nullptr, 0, NI_NUMERICHOST) == EAI_OVERFLOW);
  freeaddrinfo(r);
  // Sin tipo: uno por tipo de socket.
  CHECK(getaddrinfo("::1", "80", nullptr, &r) == 0 && count(r, AF_INET6) == 3);
  freeaddrinfo(r);
  // La interfaz de una dirección de enlace va y vuelve.
  CHECK(getaddrinfo("fe80::1%lo", nullptr, &h, &r) == 0);
  CHECK(((struct sockaddr_in6 *)r->ai_addr)->sin6_scope_id == if_nametoindex("lo"));
  CHECK(getnameinfo(r->ai_addr, r->ai_addrlen, host, sizeof host, nullptr, 0, NI_NUMERICHOST) == 0);
  CHECK(strcmp(host, "fe80::1%lo") == 0);
  freeaddrinfo(r);
  // Sin máquina.
  h.ai_flags = AI_PASSIVE;
  h.ai_family = AF_INET;
  CHECK(getaddrinfo(nullptr, "80", &h, &r) == 0 && ((struct sockaddr_in *)r->ai_addr)->sin_addr.s_addr == 0);
  freeaddrinfo(r);
  h.ai_flags = 0;
  CHECK(getaddrinfo(nullptr, "80", &h, &r) == 0 &&
        ((struct sockaddr_in *)r->ai_addr)->sin_addr.s_addr == htonl(INADDR_LOOPBACK));
  freeaddrinfo(r);
  CHECK(getaddrinfo("localhost", nullptr, &h, &r) == 0 && count(r, AF_INET) == 1);
  freeaddrinfo(r);
  CHECK(getaddrinfo("algo.localhost", nullptr, &h, &r) == 0 && count(r, AF_INET) == 1);
  freeaddrinfo(r);
  // Una IPv4 pedida como IPv6.
  h = (struct addrinfo){.ai_family = AF_INET6, .ai_socktype = SOCK_DGRAM, .ai_flags = AI_V4MAPPED | AI_CANONNAME};
  CHECK(getaddrinfo("192.0.2.1", nullptr, &h, &r) == 0 && r->ai_family == AF_INET6 && r->ai_protocol == IPPROTO_UDP);
  CHECK(IN6_IS_ADDR_V4MAPPED(&((struct sockaddr_in6 *)r->ai_addr)->sin6_addr) && strcmp(r->ai_canonname, "192.0.2.1") == 0);
  freeaddrinfo(r);

  // Errores.
  h = (struct addrinfo){.ai_flags = AI_NUMERICHOST};
  CHECK(getaddrinfo("example.com", nullptr, &h, &r) == EAI_NONAME);
  CHECK(getaddrinfo(nullptr, nullptr, nullptr, &r) == EAI_NONAME);
  h = (struct addrinfo){.ai_family = AF_UNIX};
  CHECK(getaddrinfo("127.0.0.1", nullptr, &h, &r) == EAI_FAMILY);
  h = (struct addrinfo){.ai_flags = 0x8000};
  CHECK(getaddrinfo("127.0.0.1", nullptr, &h, &r) == EAI_BADFLAGS);
  h = (struct addrinfo){.ai_socktype = SOCK_STREAM, .ai_protocol = IPPROTO_UDP};
  CHECK(getaddrinfo("127.0.0.1", nullptr, &h, &r) == EAI_SOCKTYPE);
  h = (struct addrinfo){.ai_family = AF_INET6};
  CHECK(getaddrinfo("127.0.0.1", nullptr, &h, &r) == EAI_NONAME);
  CHECK(getaddrinfo("127.0.0.1", "no-hay-tal-servicio", nullptr, &r) == EAI_SERVICE);
  CHECK(getaddrinfo("127.0.0.1", "99999", nullptr, &r) == EAI_SERVICE);
  CHECK(strcmp(gai_strerror(EAI_NONAME), "Name or service not known") == 0);
  // Los nombres de servicio, si está /etc/services.
  if (access("/etc/services", R_OK) == 0) {
    h = (struct addrinfo){.ai_socktype = SOCK_STREAM};
    CHECK(getaddrinfo("127.0.0.1", "https", &h, &r) == 0 && ((struct sockaddr_in *)r->ai_addr)->sin_port == htons(443));
    CHECK(getnameinfo(r->ai_addr, r->ai_addrlen, nullptr, 0, serv, sizeof serv, 0) == 0 && strcmp(serv, "https") == 0);
    freeaddrinfo(r);
  }
}

int main(void) {
  test_text();
  test_names();
  test_interfaces();
  test_getaddrinfo();
  FINISH("net");
}
