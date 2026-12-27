// getifaddrs por netlink (rtnetlink(7)), y if_nametoindex/if_indextoname.
//
// Una entrada AF_PACKET por interfaz (su dirección de hardware) y una por cada dirección IPv4 o IPv6, como en glibc.

#include <errno.h>
#include <ifaddrs.h>
#include <linux/if_packet.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <linux/sockios.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

union any {
  struct sockaddr sa;
  struct sockaddr_in in;
  struct sockaddr_in6 in6;
  struct sockaddr_ll ll;
};

// Un solo bloque por entrada. `ifa` va primero: freeifaddrs libera su puntero.
struct entry {
  struct ifaddrs ifa;
  union any addr, mask, other;
  unsigned index;
  char name[IFNAMSIZ];
};

struct list {
  struct entry *first, *last;
};

static struct entry *append(struct list *l) {
  struct entry *e = calloc(1, sizeof *e);
  if (e == nullptr)
    return nullptr;
  e->ifa.ifa_name = e->name;
  if (l->last != nullptr)
    l->last->ifa.ifa_next = &e->ifa;
  else
    l->first = e;
  l->last = e;
  return e;
}

void freeifaddrs(struct ifaddrs *i) {
  while (i != nullptr) {
    struct ifaddrs *next = i->ifa_next;
    free(i);
    i = next;
  }
}

static struct sockaddr *put(union any *a, int family, const void *bytes, size_t n, unsigned scope) {
  if (family == AF_INET && n == sizeof a->in.sin_addr) {
    a->in.sin_family = AF_INET;
    memcpy(&a->in.sin_addr, bytes, n);
  } else if (family == AF_INET6 && n == sizeof a->in6.sin6_addr) {
    a->in6.sin6_family = AF_INET6;
    memcpy(&a->in6.sin6_addr, bytes, n);
    // Una dirección de enlace sólo tiene sentido con su interfaz.
    if (IN6_IS_ADDR_LINKLOCAL(&a->in6.sin6_addr) || IN6_IS_ADDR_MC_LINKLOCAL(&a->in6.sin6_addr))
      a->in6.sin6_scope_id = scope;
  } else {
    return nullptr;
  }
  return &a->sa;
}

static bool put_hw(union any *a, const struct ifinfomsg *ifi, const struct rtattr *r) {
  size_t n = RTA_PAYLOAD(r);
  // Direcciones de hasta 20 bytes (InfiniBand) entran después de sll_addr[8]: union any tiene lugar.
  if (n > sizeof *a - offsetof(struct sockaddr_ll, sll_addr))
    return false;
  a->ll.sll_family = AF_PACKET;
  a->ll.sll_ifindex = ifi->ifi_index;
  a->ll.sll_hatype = ifi->ifi_type;
  a->ll.sll_halen = (unsigned char)n;
  memcpy((char *)a + offsetof(struct sockaddr_ll, sll_addr), RTA_DATA(r), n);
  return true;
}

static int on_link(struct list *l, struct nlmsghdr *h) {
  struct ifinfomsg *ifi = NLMSG_DATA(h);
  struct entry *e = append(l);
  if (e == nullptr)
    return -1;
  e->index = (unsigned)ifi->ifi_index;
  e->ifa.ifa_flags = ifi->ifi_flags;
  int left = (int)IFLA_PAYLOAD(h);
  for (struct rtattr *r = IFLA_RTA(ifi); RTA_OK(r, left); r = RTA_NEXT(r, left)) {
    if (r->rta_type == IFLA_IFNAME)
      snprintf(e->name, sizeof e->name, "%.*s", (int)RTA_PAYLOAD(r), (const char *)RTA_DATA(r));
    else if (r->rta_type == IFLA_ADDRESS && put_hw(&e->addr, ifi, r))
      e->ifa.ifa_addr = &e->addr.sa;
    else if (r->rta_type == IFLA_BROADCAST && put_hw(&e->other, ifi, r))
      e->ifa.ifa_broadaddr = &e->other.sa;
  }
  return 0;
}

static int on_addr(struct list *l, struct nlmsghdr *h) {
  struct ifaddrmsg *m = NLMSG_DATA(h);
  const struct rtattr *local = nullptr, *address = nullptr, *broadcast = nullptr, *label = nullptr;
  int left = (int)IFA_PAYLOAD(h);
  for (struct rtattr *r = IFA_RTA(m); RTA_OK(r, left); r = RTA_NEXT(r, left))
    switch (r->rta_type) {
    case IFA_LOCAL: local = r; break;
    case IFA_ADDRESS: address = r; break;
    case IFA_BROADCAST: broadcast = r; break;
    case IFA_LABEL: label = r; break;
    }
  if ((m->ifa_family != AF_INET && m->ifa_family != AF_INET6) || (local == nullptr && address == nullptr))
    return 0;
  const struct entry *link = l->first;
  while (link != nullptr && link->index != m->ifa_index)
    link = (const struct entry *)link->ifa.ifa_next;
  if (link == nullptr) // la interfaz apareció entre las dos consultas
    return 0;
  struct entry *e = append(l);
  if (e == nullptr)
    return -1;
  // index queda en 0: las búsquedas de arriba tienen que dar con la interfaz, no con otra dirección.
  e->ifa.ifa_flags = link->ifa.ifa_flags;
  memcpy(e->name, link->name, sizeof e->name);
  if (label != nullptr)
    snprintf(e->name, sizeof e->name, "%.*s", (int)RTA_PAYLOAD(label), (const char *)RTA_DATA(label));
  // En un enlace punto a punto, LOCAL es la propia y ADDRESS la del otro lado; en los demás son iguales o falta LOCAL.
  const struct rtattr *own = local != nullptr ? local : address;
  e->ifa.ifa_addr = put(&e->addr, m->ifa_family, RTA_DATA(own), RTA_PAYLOAD(own), m->ifa_index);
  if (local != nullptr && address != nullptr && (link->ifa.ifa_flags & IFF_POINTOPOINT))
    e->ifa.ifa_dstaddr = put(&e->other, m->ifa_family, RTA_DATA(address), RTA_PAYLOAD(address), m->ifa_index);
  else if (broadcast != nullptr)
    e->ifa.ifa_broadaddr = put(&e->other, m->ifa_family, RTA_DATA(broadcast), RTA_PAYLOAD(broadcast), m->ifa_index);
  uint8_t mask[16] = {};
  size_t n = m->ifa_family == AF_INET ? 4 : 16;
  for (size_t i = 0; i < m->ifa_prefixlen && i < n * 8; i++)
    mask[i / 8] |= (uint8_t)(0x80 >> i % 8);
  e->ifa.ifa_netmask = put(&e->mask, m->ifa_family, mask, n, 0);
  return 0;
}

// Pide todo lo de un tipo. 1 si el kernel avisó que cambió mientras lo mandaba: hay que empezar de nuevo.
static int dump(int fd, unsigned short type, unsigned seq, char *buf, size_t size,
                int (*each)(struct list *, struct nlmsghdr *), struct list *l) {
  struct {
    struct nlmsghdr h;
    struct ifinfomsg body; // sirve para los dos pedidos: sólo importa que la familia sea AF_UNSPEC
  } req = {.h = {.nlmsg_len = sizeof req, .nlmsg_type = type, .nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP, .nlmsg_seq = seq}};
  struct sockaddr_nl kernel = {.nl_family = AF_NETLINK};
  if (sendto(fd, &req, sizeof req, 0, (struct sockaddr *)&kernel, sizeof kernel) < 0)
    return -1;
  bool changed = false;
  for (;;) {
    struct sockaddr_nl from;
    struct iovec iov = {.iov_base = buf, .iov_len = size};
    struct msghdr msg = {.msg_name = &from, .msg_namelen = sizeof from, .msg_iov = &iov, .msg_iovlen = 1};
    ssize_t got = recvmsg(fd, &msg, 0);
    if (got < 0 && errno == EINTR)
      continue;
    if (got < 0)
      return -1;
    if (msg.msg_flags & MSG_TRUNC) {
      errno = EMSGSIZE;
      return -1;
    }
    if (from.nl_pid != 0) // no lo mandó el kernel
      continue;
    unsigned left = (unsigned)got;
    for (struct nlmsghdr *h = (struct nlmsghdr *)(void *)buf; NLMSG_OK(h, left); h = NLMSG_NEXT(h, left)) {
      if (h->nlmsg_seq != seq)
        continue;
      changed |= (h->nlmsg_flags & NLM_F_DUMP_INTR) != 0;
      if (h->nlmsg_type == NLMSG_DONE)
        return changed;
      if (h->nlmsg_type == NLMSG_ERROR) {
        errno = -((struct nlmsgerr *)NLMSG_DATA(h))->error;
        return -1;
      }
      if (each(l, h) < 0)
        return -1;
    }
  }
}

int getifaddrs(struct ifaddrs **out) {
  enum { BUF = 32 * 1024, TRIES = 10 }; // el kernel no manda más de 32 KiB por mensaje
  int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE);
  if (fd < 0)
    return -1;
  char *buf = malloc(BUF);
  struct list l = {};
  int r = buf == nullptr ? -1 : 1;
  for (unsigned i = 0; r == 1 && i < TRIES; i++) {
    freeifaddrs(l.first != nullptr ? &l.first->ifa : nullptr);
    l = (struct list){};
    r = dump(fd, RTM_GETLINK, 2 * i + 1, buf, BUF, on_link, &l);
    if (r == 0)
      r = dump(fd, RTM_GETADDR, 2 * i + 2, buf, BUF, on_addr, &l);
  }
  int err = r == 1 ? EAGAIN : errno;
  free(buf);
  close(fd);
  if (r != 0) {
    freeifaddrs(l.first != nullptr ? &l.first->ifa : nullptr);
    errno = err;
    return -1;
  }
  *out = l.first != nullptr ? &l.first->ifa : nullptr;
  return 0;
}

static int ask(unsigned long what, struct ifreq *req) {
  int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0); // cualquier socket sirve para estos ioctl
  if (fd < 0)
    return -1;
  int r = ioctl(fd, what, req), err = errno;
  close(fd);
  errno = err;
  return r;
}

unsigned int if_nametoindex(const char *name) {
  struct ifreq req = {};
  size_t n = strlen(name);
  if (n >= sizeof req.ifr_name) {
    errno = ENODEV;
    return 0;
  }
  memcpy(req.ifr_name, name, n);
  return ask(SIOCGIFINDEX, &req) < 0 ? 0 : (unsigned)req.ifr_ifindex;
}

char *if_indextoname(unsigned int index, char *name) {
  struct ifreq req = {.ifr_ifindex = (int)index};
  if (ask(SIOCGIFNAME, &req) < 0) {
    if (errno == ENODEV)
      errno = ENXIO; // lo que dice POSIX
    return nullptr;
  }
  return memcpy(name, req.ifr_name, IFNAMSIZ);
}
