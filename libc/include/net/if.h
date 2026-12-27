// <net/if.h>: struct ifreq e IFF_* son los del kernel (linux/if.h). LLVM libc 22.1.8 no lo trae. Ver src/net/ifaddrs.c.
#pragma once

#include <__llvm-libc-common.h>
#include <linux/if.h>
#include <sys/socket.h>

#define IF_NAMESIZE IFNAMSIZ

__BEGIN_C_DECLS

unsigned int if_nametoindex(const char *) __NOEXCEPT; // 0 si no existe
char *if_indextoname(unsigned int, char *) __NOEXCEPT;

__END_C_DECLS
