// <ifaddrs.h>: las interfaces de red y sus direcciones. LLVM libc 22.1.8 no lo trae. Ver src/net/ifaddrs.c.
#pragma once

#include <__llvm-libc-common.h>
#include <sys/socket.h>

struct ifaddrs {
  struct ifaddrs *ifa_next;
  char *ifa_name;
  unsigned int ifa_flags; // IFF_* de <net/if.h>
  struct sockaddr *ifa_addr;
  struct sockaddr *ifa_netmask;
  union {
    struct sockaddr *ifu_broadaddr;
    struct sockaddr *ifu_dstaddr;
  } ifa_ifu;
  void *ifa_data; // siempre nullptr: las estadísticas de la interfaz no se piden
};
#define ifa_broadaddr ifa_ifu.ifu_broadaddr
#define ifa_dstaddr ifa_ifu.ifu_dstaddr

__BEGIN_C_DECLS

int getifaddrs(struct ifaddrs **) __NOEXCEPT;
void freeifaddrs(struct ifaddrs *) __NOEXCEPT;

__END_C_DECLS
