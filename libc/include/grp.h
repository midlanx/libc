// <grp.h>: LLVM libc 22.1.8 no lo trae. Lee /etc/group y nada más, con los límites de <pwd.h>.
#pragma once

#include <__llvm-libc-common.h>
#include <stddef.h>
#include <sys/types.h>

struct group {
  char *gr_name;
  char *gr_passwd;
  gid_t gr_gid;
  char **gr_mem;
};

__BEGIN_C_DECLS

int getgrgid_r(gid_t, struct group *__restrict, char *__restrict, size_t, struct group **__restrict) __NOEXCEPT;
int getgrnam_r(const char *__restrict, struct group *__restrict, char *__restrict, size_t,
               struct group **__restrict) __NOEXCEPT;

__END_C_DECLS
