// <libgen.h>: basename y dirname con semántica POSIX (modifican su argumento).
#pragma once

#include "__llvm-libc-common.h"

__BEGIN_C_DECLS

char *basename(char *) __NOEXCEPT;
char *dirname(char *) __NOEXCEPT;

__END_C_DECLS
