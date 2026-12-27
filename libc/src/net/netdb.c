// getaddrinfo y getnameinfo: /etc/hosts primero y DNS después. Los límites están en <netdb.h>.

#include <arpa/inet.h>
#include <errno.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "internal/text_file.h"
#include "net/dns.h"

const char *gai_strerror(int e) {
  switch (e) {
  case 0: return "Success";
  case EAI_BADFLAGS: return "Invalid flags";
  case EAI_NONAME: return "Name or service not known";
  case EAI_AGAIN: return "Temporary failure in name resolution";
  case EAI_FAIL: return "Non-recoverable failure in name resolution";
  case EAI_FAMILY: return "Address family not supported";
  case EAI_SOCKTYPE: return "Socket type not supported";
  case EAI_SERVICE: return "Service not supported for socket type";
  case EAI_MEMORY: return "Out of memory";
  case EAI_SYSTEM: return "System error";
  case EAI_OVERFLOW: return "Argument buffer overflow";
  default: return "Unknown error";
  }
}

// ---- direcciones ----

struct address {
  int family;
  uint8_t bytes[16];
  unsigned scope;
  int order; // para ordenar: menor va primero
};
enum { ADDRESSES_MAX = DNS_ANSWERS_MAX };
struct addresses {
  int n;
  struct address a[ADDRESSES_MAX];
  char canon[DNS_NAME_MAX];
};

static void add(struct addresses *l, int family, const void *bytes, unsigned scope) {
  if (l->n == ADDRESSES_MAX)
    return;
  struct address *a = &l->a[l->n];
  *a = (struct address){.family = family, .scope = scope};
  memcpy(a->bytes, bytes, family == AF_INET ? 4 : 16);
  for (int i = 0; i < l->n; i++) // /etc/hosts suele repetir
    if (l->a[i].family == family && l->a[i].scope == scope && memcmp(l->a[i].bytes, a->bytes, 16) == 0)
      return;
  l->n++;
}

// Una dirección escrita con números, con la interfaz si la lleva ("fe80::1%eth0").
static bool parse_numeric(const char *text, struct addresses *l) {
  struct in_addr v4;
  struct in6_addr v6;
  // inet_aton: POSIX pide las formas viejas ("127.1"). Sólo se le pasa lo que parece un número.
  if (text[0] >= '0' && text[0] <= '9' && text[strspn(text, "0123456789abcdefABCDEFxX.")] == '\0' &&
      inet_aton(text, &v4) == 1) {
    add(l, AF_INET, &v4, 0);
    return true;
  }
  char addr[INET6_ADDRSTRLEN];
  size_t n = strcspn(text, "%");
  if (n >= sizeof addr)
    return false;
  memcpy(addr, text, n);
  addr[n] = '\0';
  if (inet_pton(AF_INET6, addr, &v6) != 1)
    return false;
  unsigned scope = 0;
  if (text[n] == '%') {
    const char *name = text + n + 1;
    char *end;
    scope = if_nametoindex(name);
    if (scope == 0) {
      unsigned long v = strtoul(name, &end, 10);
      if (*name < '0' || *name > '9' || *end != '\0' || v == 0 || v > UINT32_MAX)
        return false;
      scope = (unsigned)v;
    }
  }
  add(l, AF_INET6, &v6, scope);
  return true;
}

static bool same_name(const char *a, const char *b) { // el punto final no cuenta
  size_t n = strlen(a), m = strlen(b);
  n -= n > 0 && a[n - 1] == '.';
  m -= m > 0 && b[m - 1] == '.';
  return n == m && strncasecmp(a, b, n) == 0;
}

// Las líneas de /etc/hosts con ese nombre: "dirección nombre alias…". Devuelve si hubo alguna.
static bool from_hosts(const char *name, struct addresses *l) {
  FILE *f = midland_open_text("/etc/hosts");
  if (f == nullptr)
    return false;
  bool found = false;
  char line[MIDLAND_LINE_MAX];
  while (midland_next_line(f, line) != nullptr) {
    char *p = line, *addr = midland_next_word(&p), *w, *canon = nullptr;
    bool hit = false;
    while (addr != nullptr && !hit && (w = midland_next_word(&p)) != nullptr) {
      if (canon == nullptr)
        canon = w;
      hit = same_name(w, name);
    }
    if (hit && parse_numeric(addr, l)) {
      if (!found && strlen(canon) < sizeof l->canon)
        strcpy(l->canon, canon);
      found = true;
    }
  }
  fclose(f);
  return found;
}

// "localhost" y lo que termina en ".localhost" es siempre esta máquina (RFC 6761 §6.3): no se pregunta afuera.
static bool is_localhost(const char *name) {
  size_t n = strlen(name);
  n -= n > 0 && name[n - 1] == '.';
  constexpr size_t L = sizeof "localhost" - 1;
  return n >= L && strncasecmp(name + n - L, "localhost", L) == 0 && (n == L || name[n - L - 1] == '.');
}

static const uint8_t v4_prefix[12] = {[10] = 0xff, [11] = 0xff};

// Deja sólo las direcciones de la familia pedida. AI_V4MAPPED: las IPv4 como ::ffff:a.b.c.d si no hay IPv6 (con AI_ALL,
// siempre).
static void keep_family(struct addresses *l, int family, int flags) {
  if (family == AF_UNSPEC)
    return;
  bool has6 = false;
  for (int i = 0; i < l->n; i++)
    has6 |= l->a[i].family == AF_INET6;
  bool map = family == AF_INET6 && (flags & AI_V4MAPPED) && (!has6 || (flags & AI_ALL));
  int n = 0;
  for (int i = 0; i < l->n; i++) {
    struct address a = l->a[i];
    if (a.family == AF_INET && map) {
      memmove(a.bytes + 12, a.bytes, 4);
      memcpy(a.bytes, v4_prefix, 12);
      a.family = AF_INET6;
    }
    if (a.family == family)
      l->a[n++] = a;
  }
  l->n = n;
}

static socklen_t to_sockaddr(const struct address *a, int port, struct sockaddr_storage *s) {
  *s = (struct sockaddr_storage){};
  if (a->family == AF_INET) {
    struct sockaddr_in *in = (struct sockaddr_in *)s;
    in->sin_family = AF_INET;
    in->sin_port = htons((uint16_t)port);
    memcpy(&in->sin_addr, a->bytes, 4);
    return sizeof *in;
  }
  struct sockaddr_in6 *in6 = (struct sockaddr_in6 *)s;
  in6->sin6_family = AF_INET6;
  in6->sin6_port = htons((uint16_t)port);
  in6->sin6_scope_id = a->scope;
  memcpy(&in6->sin6_addr, a->bytes, 16);
  return sizeof *in6;
}

// La precedencia de la tabla de RFC 6724 §2.1.
static int precedence(const struct address *a) {
  const uint8_t *b = a->bytes;
  if (a->family == AF_INET || memcmp(b, v4_prefix, 12) == 0)
    return 35;
  if (memcmp(b, &in6addr_loopback, 16) == 0)
    return 50;
  if (b[0] == 0x20 && b[1] == 0x02)
    return 30;
  if (b[0] == 0x20 && b[1] == 0x01 && b[2] == 0 && b[3] == 0)
    return 5;
  return (b[0] & 0xfe) == 0xfc ? 3 : 40;
}

// De RFC 6724 sólo las reglas 1 (primero a las que se puede llegar) y 6 (precedencia); las demás dejan el orden en que
// vinieron. Conectar un socket UDP no manda nada: pregunta si hay ruta.
static void sort(struct addresses *l) {
  if (l->n < 2)
    return;
  for (int i = 0; i < l->n; i++) {
    struct sockaddr_storage s;
    socklen_t len = to_sockaddr(&l->a[i], 9, &s);
    int fd = socket(s.ss_family, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    bool reachable = fd >= 0 && connect(fd, (struct sockaddr *)&s, len) == 0;
    if (fd >= 0)
      close(fd);
    l->a[i].order = (reachable ? 0 : 100) - precedence(&l->a[i]);
  }
  for (int i = 1; i < l->n; i++) { // inserción: estable, y son pocas
    struct address a = l->a[i];
    int j = i;
    for (; j > 0 && l->a[j - 1].order > a.order; j--)
      l->a[j] = l->a[j - 1];
    l->a[j] = a;
  }
}

// AI_ADDRCONFIG: qué familias tiene esta máquina, sin contar loopback.
static void configured(bool *v4, bool *v6) {
  struct ifaddrs *all;
  *v4 = *v6 = true;
  if (getifaddrs(&all) != 0)
    return; // no se sabe: se pregunta por las dos
  *v4 = *v6 = false;
  for (const struct ifaddrs *i = all; i != nullptr; i = i->ifa_next)
    if (i->ifa_addr != nullptr && !(i->ifa_flags & IFF_LOOPBACK)) {
      *v4 |= i->ifa_addr->sa_family == AF_INET;
      *v6 |= i->ifa_addr->sa_family == AF_INET6;
    }
  freeifaddrs(all);
}

static int from_dns(const char *name, int family, int flags, struct addresses *l) {
  bool v4 = true, v6 = true;
  if (flags & AI_ADDRCONFIG)
    configured(&v4, &v6);
  v4 &= family != AF_INET6 || (flags & AI_V4MAPPED);
  v6 &= family != AF_INET;
  if (!v4 && !v6)
    return EAI_NONAME;
  struct dns_result *r = malloc(sizeof *r); // 17 KiB: no va en la pila de un hilo
  if (r == nullptr)
    return EAI_MEMORY;
  int err = midland_dns_lookup(name, (int[2]){v4 ? DNS_A : 0, v6 ? DNS_AAAA : 0}, true, r);
  if (err == 0) {
    for (int i = 0; i < r->n; i++)
      add(l, r->answer[i].type == DNS_A ? AF_INET : AF_INET6, r->answer[i].addr, 0);
    strcpy(l->canon, r->canon);
  }
  free(r);
  return err;
}

// ---- servicios ----

struct kind {
  int type, protocol;
  const char *name; // en /etc/services
};
static const struct kind kinds[] = {
    {SOCK_STREAM, IPPROTO_TCP, "tcp"}, {SOCK_DGRAM, IPPROTO_UDP, "udp"}, {SOCK_RAW, 0, nullptr}};
enum { KINDS = sizeof kinds / sizeof kinds[0] };

// Una línea de /etc/services: "nombre puerto/protocolo alias…". Busca por nombre o, si es nulo, por puerto (y deja el
// nombre en `out`). Devuelve el puerto, o -1.
static int find_service(const char *name, int port, const char *protocol, char *out, size_t size) {
  FILE *f = midland_open_text("/etc/services");
  if (f == nullptr)
    return -1;
  char line[MIDLAND_LINE_MAX];
  int found = -1;
  while (found < 0 && midland_next_line(f, line) != nullptr) {
    char *p = line, *service = midland_next_word(&p);
    char *where = service != nullptr ? midland_next_word(&p) : nullptr, *slash;
    if (where == nullptr)
      continue;
    long v = strtol(where, &slash, 10);
    if (*slash != '/' || strcmp(slash + 1, protocol) != 0 || v < 0 || v > 65535)
      continue;
    if (name == nullptr) {
      if (v == port && strlen(service) < size) {
        strcpy(out, service);
        found = (int)v;
      }
      continue;
    }
    for (char *w = service; w != nullptr && found < 0; w = midland_next_word(&p))
      if (strcmp(w, name) == 0)
        found = (int)v;
  }
  fclose(f);
  return found;
}

// ---- getaddrinfo ----

// Un solo bloque por resultado. `ai` va primero: freeaddrinfo libera su puntero.
struct result {
  struct addrinfo ai;
  struct sockaddr_storage addr;
  char canon[];
};

void freeaddrinfo(struct addrinfo *ai) {
  while (ai != nullptr) {
    struct addrinfo *next = ai->ai_next;
    free(ai);
    ai = next;
  }
}

static int resolve(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **out) {
  constexpr int known = AI_PASSIVE | AI_CANONNAME | AI_NUMERICHOST | AI_V4MAPPED | AI_ALL | AI_ADDRCONFIG | AI_NUMERICSERV;
  struct addrinfo h = hints != nullptr ? *hints : (struct addrinfo){.ai_flags = AI_V4MAPPED | AI_ADDRCONFIG};
  if (node == nullptr && service == nullptr)
    return EAI_NONAME;
  if ((h.ai_flags & ~known) || ((h.ai_flags & AI_CANONNAME) && node == nullptr))
    return EAI_BADFLAGS;
  if (h.ai_family != AF_UNSPEC && h.ai_family != AF_INET && h.ai_family != AF_INET6)
    return EAI_FAMILY;

  // Los tipos de socket que coinciden con lo pedido, y el puerto en cada uno.
  int port[KINDS], usable = 0;
  bool type_ok = false;
  for (int k = 0; k < KINDS; k++) {
    port[k] = -1;
    if ((h.ai_socktype != 0 && h.ai_socktype != kinds[k].type) ||
        (h.ai_protocol != 0 && kinds[k].protocol != 0 && h.ai_protocol != kinds[k].protocol) ||
        (h.ai_protocol != 0 && kinds[k].protocol == 0 && h.ai_socktype == 0))
      continue;
    type_ok = true;
    if (service == nullptr) {
      port[k] = 0;
    } else {
      char *end;
      unsigned long v = strtoul(service, &end, 10);
      if (service[0] >= '0' && service[0] <= '9' && *end == '\0')
        port[k] = v <= 65535 ? (int)v : -1;
      else if (h.ai_flags & AI_NUMERICSERV)
        return EAI_NONAME;
      else if (kinds[k].name != nullptr)
        port[k] = find_service(service, 0, kinds[k].name, nullptr, 0);
    }
    usable += port[k] >= 0;
  }
  if (!type_ok)
    return EAI_SOCKTYPE;
  if (usable == 0)
    return EAI_SERVICE;

  struct addresses *l = calloc(1, sizeof *l);
  if (l == nullptr)
    return EAI_MEMORY;
  int err = 0;
  if (node == nullptr) {
    // Sin máquina: cualquier dirección para escuchar, o esta máquina para conectar.
    bool passive = h.ai_flags & AI_PASSIVE;
    struct in_addr v4 = {.s_addr = htonl(passive ? INADDR_ANY : INADDR_LOOPBACK)};
    if (passive)
      add(l, AF_INET, &v4, 0);
    add(l, AF_INET6, passive ? &in6addr_any : &in6addr_loopback, 0);
    if (!passive)
      add(l, AF_INET, &v4, 0);
    h.ai_flags &= ~AI_V4MAPPED;
  } else if (parse_numeric(node, l)) {
    if (strlen(node) < sizeof l->canon)
      strcpy(l->canon, node);
  } else if (h.ai_flags & AI_NUMERICHOST) {
    err = EAI_NONAME;
  } else if (from_hosts(node, l)) {
  } else if (is_localhost(node)) {
    add(l, AF_INET6, &in6addr_loopback, 0);
    add(l, AF_INET, &(struct in_addr){.s_addr = htonl(INADDR_LOOPBACK)}, 0);
    if (strlen(node) < sizeof l->canon)
      strcpy(l->canon, node);
  } else {
    err = from_dns(node, h.ai_family, h.ai_flags, l);
  }
  if (err == 0) {
    keep_family(l, h.ai_family, h.ai_flags);
    if (l->n == 0)
      err = EAI_NONAME;
    if (node != nullptr)
      sort(l);
  }

  struct addrinfo *first = nullptr, **last = &first;
  size_t canon = (h.ai_flags & AI_CANONNAME) ? strlen(l->canon) + 1 : 0; // sólo en el primero
  for (int i = 0; err == 0 && i < l->n; i++)
    for (int k = 0; err == 0 && k < KINDS; k++) {
      if (port[k] < 0)
        continue;
      struct result *r = calloc(1, sizeof *r + canon);
      if (r == nullptr) {
        err = EAI_MEMORY;
        break;
      }
      r->ai = (struct addrinfo){
          .ai_flags = h.ai_flags,
          .ai_family = l->a[i].family,
          .ai_socktype = kinds[k].type,
          .ai_protocol = kinds[k].protocol != 0 ? kinds[k].protocol : h.ai_protocol,
          .ai_addrlen = to_sockaddr(&l->a[i], port[k], &r->addr),
          .ai_addr = (struct sockaddr *)&r->addr,
      };
      if (canon > 0) {
        r->ai.ai_canonname = memcpy(r->canon, l->canon, canon);
        canon = 0;
      }
      *last = &r->ai;
      last = &r->ai.ai_next;
    }
  free(l);
  if (err != 0)
    freeaddrinfo(first);
  else
    *out = first;
  return err;
}

int getaddrinfo(const char *restrict node, const char *restrict service, const struct addrinfo *restrict hints,
                struct addrinfo **restrict out) {
  int saved = errno;
  int err = resolve(node, service, hints, out);
  errno = saved;
  return err;
}

// ---- getnameinfo ----

// El nombre de una dirección: /etc/hosts, y si no el registro PTR.
static int name_of(const struct address *a, char out[static DNS_NAME_MAX]) {
  FILE *f = midland_open_text("/etc/hosts");
  char line[MIDLAND_LINE_MAX];
  bool found = false;
  struct addresses *l = calloc(1, sizeof *l);
  while (l != nullptr && f != nullptr && !found && midland_next_line(f, line) != nullptr) {
    char *p = line, *addr = midland_next_word(&p), *name = addr != nullptr ? midland_next_word(&p) : nullptr;
    l->n = 0;
    if (name != nullptr && strlen(name) < DNS_NAME_MAX && parse_numeric(addr, l) && l->a[0].family == a->family &&
        memcmp(l->a[0].bytes, a->bytes, 16) == 0) {
      strcpy(out, name);
      found = true;
    }
  }
  if (f != nullptr)
    fclose(f);
  free(l);
  if (found)
    return 0;

  char question[sizeof "ip6.arpa" + 64];
  const uint8_t *b = a->bytes;
  if (a->family == AF_INET) {
    snprintf(question, sizeof question, "%d.%d.%d.%d.in-addr.arpa", b[3], b[2], b[1], b[0]);
  } else {
    for (int i = 0; i < 16; i++)
      snprintf(question + 4 * i, 5, "%x.%x.", b[15 - i] & 0xf, b[15 - i] >> 4);
    strcpy(question + 64, "ip6.arpa");
  }
  struct dns_result *r = malloc(sizeof *r);
  if (r == nullptr)
    return EAI_MEMORY;
  int err = midland_dns_lookup(question, (int[2]){DNS_PTR, 0}, false, r);
  if (err == 0)
    strcpy(out, r->answer[0].name);
  free(r);
  return err;
}

static int copy_out(char *out, socklen_t size, const char *text) {
  size_t n = strlen(text) + 1;
  if (n > size)
    return EAI_OVERFLOW;
  memcpy(out, text, n);
  return 0;
}

// NI_NOFQDN se acepta y no cambia nada: el dominio de esta máquina no se sabe, y el nombre va entero.
static int describe(const struct sockaddr *sa, socklen_t len, char *host, socklen_t hostlen, char *serv,
                    socklen_t servlen, int flags) {
  constexpr int known = NI_NUMERICHOST | NI_NUMERICSERV | NI_NOFQDN | NI_NAMEREQD | NI_DGRAM;
  if (flags & ~known)
    return EAI_BADFLAGS;
  struct address a = {};
  int port;
  if (len >= sizeof(struct sockaddr_in) && sa->sa_family == AF_INET) {
    const struct sockaddr_in *in = (const struct sockaddr_in *)(const void *)sa;
    a.family = AF_INET;
    memcpy(a.bytes, &in->sin_addr, 4);
    port = ntohs(in->sin_port);
  } else if (len >= sizeof(struct sockaddr_in6) && sa->sa_family == AF_INET6) {
    const struct sockaddr_in6 *in6 = (const struct sockaddr_in6 *)(const void *)sa;
    a.family = AF_INET6;
    memcpy(a.bytes, &in6->sin6_addr, 16);
    a.scope = in6->sin6_scope_id;
    port = ntohs(in6->sin6_port);
  } else {
    return EAI_FAMILY;
  }
  bool want_host = host != nullptr && hostlen > 0, want_serv = serv != nullptr && servlen > 0;
  if (!want_host && !want_serv)
    return EAI_NONAME;

  if (want_host) {
    char text[DNS_NAME_MAX + IF_NAMESIZE];
    int err = (flags & NI_NUMERICHOST) ? EAI_NONAME : name_of(&a, text);
    if (err == EAI_MEMORY)
      return err;
    if (err != 0 && (flags & NI_NAMEREQD))
      return err;
    if (err != 0) { // sin nombre: la dirección
      inet_ntop(a.family, a.bytes, text, sizeof text);
      if (a.scope != 0) {
        char name[IF_NAMESIZE];
        size_t n = strlen(text);
        if (if_indextoname(a.scope, name) != nullptr)
          snprintf(text + n, sizeof text - n, "%%%s", name);
        else
          snprintf(text + n, sizeof text - n, "%%%u", a.scope);
      }
    }
    if ((err = copy_out(host, hostlen, text)) != 0)
      return err;
  }
  if (want_serv) {
    char text[NI_MAXSERV];
    if ((flags & NI_NUMERICSERV) ||
        find_service(nullptr, port, (flags & NI_DGRAM) ? "udp" : "tcp", text, sizeof text) < 0)
      snprintf(text, sizeof text, "%d", port);
    return copy_out(serv, servlen, text);
  }
  return 0;
}

int getnameinfo(const struct sockaddr *restrict sa, socklen_t len, char *restrict host, socklen_t hostlen,
                char *restrict serv, socklen_t servlen, int flags) {
  int saved = errno;
  int err = describe(sa, len, host, hostlen, serv, servlen, flags);
  errno = saved;
  return err;
}
