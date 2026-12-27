// <sys/xattr.h>: los atributos extendidos de un archivo. LLVM libc 22.1.8 no lo trae. XATTR_CREATE y XATTR_REPLACE
// salen de la UAPI. Ver src/xattr.c.
#pragma once

#include <__llvm-libc-common.h>
#include <linux/xattr.h>
#include <stddef.h>
#include <sys/types.h>

__BEGIN_C_DECLS

ssize_t getxattr(const char *, const char *, void *, size_t) __NOEXCEPT;
ssize_t lgetxattr(const char *, const char *, void *, size_t) __NOEXCEPT;
ssize_t fgetxattr(int, const char *, void *, size_t) __NOEXCEPT;
int setxattr(const char *, const char *, const void *, size_t, int) __NOEXCEPT;
int lsetxattr(const char *, const char *, const void *, size_t, int) __NOEXCEPT;
int fsetxattr(int, const char *, const void *, size_t, int) __NOEXCEPT;
ssize_t listxattr(const char *, char *, size_t) __NOEXCEPT;
ssize_t llistxattr(const char *, char *, size_t) __NOEXCEPT;
ssize_t flistxattr(int, char *, size_t) __NOEXCEPT;
int removexattr(const char *, const char *) __NOEXCEPT;
int lremovexattr(const char *, const char *) __NOEXCEPT;
int fremovexattr(int, const char *) __NOEXCEPT;

__END_C_DECLS
