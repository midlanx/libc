// Los atributos extendidos: una syscall por función. Las l* no siguen un enlace simbólico final.

#include <sys/syscall.h>
#include <sys/xattr.h>

#include "internal/syscall_ret.h"

ssize_t getxattr(const char *path, const char *name, void *value, size_t size) {
  return midland_syscall(SYS_getxattr, (long)path, (long)name, (long)value, (long)size, 0, 0);
}
ssize_t lgetxattr(const char *path, const char *name, void *value, size_t size) {
  return midland_syscall(SYS_lgetxattr, (long)path, (long)name, (long)value, (long)size, 0, 0);
}
ssize_t fgetxattr(int fd, const char *name, void *value, size_t size) {
  return midland_syscall(SYS_fgetxattr, fd, (long)name, (long)value, (long)size, 0, 0);
}
int setxattr(const char *path, const char *name, const void *value, size_t size, int flags) {
  return (int)midland_syscall(SYS_setxattr, (long)path, (long)name, (long)value, (long)size, flags, 0);
}
int lsetxattr(const char *path, const char *name, const void *value, size_t size, int flags) {
  return (int)midland_syscall(SYS_lsetxattr, (long)path, (long)name, (long)value, (long)size, flags, 0);
}
int fsetxattr(int fd, const char *name, const void *value, size_t size, int flags) {
  return (int)midland_syscall(SYS_fsetxattr, fd, (long)name, (long)value, (long)size, flags, 0);
}
ssize_t listxattr(const char *path, char *list, size_t size) {
  return midland_syscall(SYS_listxattr, (long)path, (long)list, (long)size, 0, 0, 0);
}
ssize_t llistxattr(const char *path, char *list, size_t size) {
  return midland_syscall(SYS_llistxattr, (long)path, (long)list, (long)size, 0, 0, 0);
}
ssize_t flistxattr(int fd, char *list, size_t size) {
  return midland_syscall(SYS_flistxattr, fd, (long)list, (long)size, 0, 0, 0);
}
int removexattr(const char *path, const char *name) {
  return (int)midland_syscall(SYS_removexattr, (long)path, (long)name, 0, 0, 0, 0);
}
int lremovexattr(const char *path, const char *name) {
  return (int)midland_syscall(SYS_lremovexattr, (long)path, (long)name, 0, 0, 0, 0);
}
int fremovexattr(int fd, const char *name) {
  return (int)midland_syscall(SYS_fremovexattr, fd, (long)name, 0, 0, 0, 0);
}
