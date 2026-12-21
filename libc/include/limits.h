
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <limits.h>
#pragma clang diagnostic pop

// LLVM libc no define PATH_MAX ni NAME_MAX: salen del UAPI (linux/limits.h), igual que PIPE_BUF, NGROUPS_MAX y los
// XATTR_*_MAX, que sí son invariantes del kernel.
#include <linux/limits.h>

// linux/limits.h trae también ARG_MAX, LINK_MAX y NR_OPEN, que en Linux NO son invariantes: ARG_MAX depende del
// límite de la pila (RLIMIT_STACK), LINK_MAX del sistema de archivos, y NR_OPEN (1024 en el header) no es el máximo de
// fds, que lo dan `fs.nr_open` y RLIMIT_NOFILE (getrlimit). POSIX pide que un límite que varía no se defina en
// <limits.h>; definirlos haría que un programa tomara el valor del kernel de compilación como cota fija. glibc hace
// lo mismo en bits/local_lim.h: incluye <linux/limits.h> y los des-define. libc/tests/limits_kernel.c lo vigila.
#undef ARG_MAX
#undef LINK_MAX
#undef NR_OPEN
