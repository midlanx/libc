// <pwd.h>: LLVM libc 22.1.8 no lo trae. Lo piden Mesa (el home cuando $HOME no está) y Swift Foundation.
//
// Lee /etc/passwd y nada más: sin NSS, sin LDAP, sin sssd. Un usuario que sólo existe en un
// directorio de red no se encuentra; el que llama tiene que tolerar "no encontrado".
#pragma once

#include <__llvm-libc-common.h>
#include <stddef.h>
#include <sys/types.h>

struct passwd {
  char *pw_name;
  char *pw_passwd;
  uid_t pw_uid;
  gid_t pw_gid;
  char *pw_gecos;
  char *pw_dir;
  char *pw_shell;
};

__BEGIN_C_DECLS

int getpwuid_r(uid_t, struct passwd *__restrict, char *__restrict, size_t,
               struct passwd **__restrict) __NOEXCEPT;
int getpwnam_r(const char *__restrict, struct passwd *__restrict, char *__restrict, size_t,
               struct passwd **__restrict) __NOEXCEPT;

// Devuelven memoria del hilo que llama (POSIX permite que sea del proceso): vale hasta su próxima llamada.
struct passwd *getpwuid(uid_t) __NOEXCEPT;
struct passwd *getpwnam(const char *) __NOEXCEPT;

__END_C_DECLS
