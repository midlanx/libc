// Overlay sobre el <sys/socket.h> de LLVM libc: lo del ABI de sockets de Linux que le falta.
//
// SOL_SOCKET y SO_* salen del UAPI (asm/socket.h), con el valor que corresponde a cada arquitectura.
// SOCK_CLOEXEC y SOCK_NONBLOCK se definen como el kernel (include/linux/net.h): son O_CLOEXEC y O_NONBLOCK.
// AF_NETLINK, AF_PACKET, MSG_TRUNC, MSG_NOSIGNAL, MSG_DONTWAIT y MSG_CMSG_CLOEXEC NO tienen header UAPI (están en include/linux/socket.h, que no
// se instala): quedan como copia, con los valores del kernel, y libc/tests/uapi_fuente.c los compara contra el
// fuente del kernel fijado (falla si cambian; sale con 77 si no hay árbol del kernel).
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <sys/socket.h>
#pragma clang diagnostic pop

#include <asm/socket.h>
#include <linux/fcntl.h>

#ifndef SOCK_CLOEXEC
#define SOCK_CLOEXEC O_CLOEXEC
#endif
#ifndef SOCK_NONBLOCK
#define SOCK_NONBLOCK O_NONBLOCK
#endif
#ifndef AF_NETLINK
#define AF_NETLINK 16
#endif
#ifndef AF_PACKET
#define AF_PACKET 17
#endif
#ifndef MSG_TRUNC
#define MSG_TRUNC 0x20 // en msg_flags: el mensaje no entró entero
#endif
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0x4000 // no mandar SIGPIPE si el otro extremo cerró
#endif
#ifndef MSG_DONTWAIT
#define MSG_DONTWAIT 0x40
#endif
#ifndef MSG_CMSG_CLOEXEC
#define MSG_CMSG_CLOEXEC 0x40000000 // fds recibidos por SCM_RIGHTS con O_CLOEXEC
#endif

// Lugar para la dirección de cualquier familia: 128 bytes, alineados como el __kernel_sockaddr_storage del kernel.
struct sockaddr_storage {
  sa_family_t ss_family;
  char __pad[128 - sizeof(sa_family_t) - sizeof(unsigned long)];
  unsigned long __align;
};

__BEGIN_C_DECLS

// Ver src/sockopt.c.
int getsockopt(int, int, int, void *__restrict, socklen_t *__restrict) __NOEXCEPT;
int setsockopt(int, int, int, const void *, socklen_t) __NOEXCEPT;

// LLVM libc 22.1.8 trae socket/bind/send pero no listen/accept. Ver src/socket.c.
int listen(int, int) __NOEXCEPT;
int accept(int, struct sockaddr *__restrict, socklen_t *__restrict) __NOEXCEPT;
int accept4(int, struct sockaddr *__restrict, socklen_t *__restrict, int) __NOEXCEPT;
int connect(int, const struct sockaddr *, socklen_t) __NOEXCEPT;
int getsockname(int, struct sockaddr *__restrict, socklen_t *__restrict) __NOEXCEPT;
int getpeername(int, struct sockaddr *__restrict, socklen_t *__restrict) __NOEXCEPT;

__END_C_DECLS
