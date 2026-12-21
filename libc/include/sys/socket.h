// Overlay sobre el <sys/socket.h> de LLVM libc: flags del ABI de sockets de Linux que faltan.
//
// Los valores son los del kernel (include/linux/net.h para SOCK_*, include/linux/socket.h para
// MSG_*); no hay header UAPI que los exporte.
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <sys/socket.h>
#pragma clang diagnostic pop

#ifndef SOCK_CLOEXEC
#define SOCK_CLOEXEC 02000000 // = O_CLOEXEC
#endif
#ifndef SOCK_NONBLOCK
#define SOCK_NONBLOCK 04000 // = O_NONBLOCK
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

// Nivel y opciones de socket más usadas (asm-generic/socket.h, iguales en x86_64).
#ifndef SOL_SOCKET
#define SOL_SOCKET 1
#define SO_DEBUG 1
#define SO_REUSEADDR 2
#define SO_TYPE 3
#define SO_ERROR 4
#define SO_DONTROUTE 5
#define SO_BROADCAST 6
#define SO_SNDBUF 7
#define SO_RCVBUF 8
#define SO_KEEPALIVE 9
#define SO_OOBINLINE 10
#define SO_LINGER 13
#define SO_REUSEPORT 15
#define SO_PASSCRED 16
#define SO_PEERCRED 17
#define SO_RCVTIMEO 20
#define SO_SNDTIMEO 21
#define SO_ACCEPTCONN 30
#endif

__BEGIN_C_DECLS

// Ver src/sockopt.c.
int getsockopt(int, int, int, void *__restrict, socklen_t *__restrict) __NOEXCEPT;
int setsockopt(int, int, int, const void *, socklen_t) __NOEXCEPT;

// LLVM libc 22.1.8 trae socket/bind/send pero no listen/accept. Ver src/socket.c.
int listen(int, int) __NOEXCEPT;
int accept(int, struct sockaddr *__restrict, socklen_t *__restrict) __NOEXCEPT;
int accept4(int, struct sockaddr *__restrict, socklen_t *__restrict, int) __NOEXCEPT;
int connect(int, const struct sockaddr *, socklen_t) __NOEXCEPT;

__END_C_DECLS
