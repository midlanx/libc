// <arpa/inet.h>, entero: el de LLVM libc 22.1.8 define in_addr como un typedef sin tag, que choca en C++ con el struct
// in_addr del kernel. inet_addr, inet_aton y htonl son las de LLVM; inet_pton e inet_ntop, de src/net/inet.c.
#pragma once

#include <netinet/in.h>

__BEGIN_C_DECLS

in_addr_t inet_addr(const char *) __NOEXCEPT;
int inet_aton(const char *, struct in_addr *) __NOEXCEPT;

// 1 si la dirección es válida, 0 si no, -1 con EAFNOSUPPORT si la familia no es AF_INET ni AF_INET6.
int inet_pton(int, const char *__restrict, void *__restrict) __NOEXCEPT;
const char *inet_ntop(int, const void *__restrict, char *__restrict, socklen_t) __NOEXCEPT;

__END_C_DECLS
