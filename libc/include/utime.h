// <utime.h>: LLVM libc 22.1.8 no lo trae. Mesa lo usa para marcar el uso de la cache de shaders
// (util/disk_cache_os.c). struct utimbuf sale de la UAPI del kernel.
#pragma once

#include <__llvm-libc-common.h>
#include <linux/utime.h>

__BEGIN_C_DECLS

// Ver src/fs.c. NULL pone las dos marcas en "ahora".
int utime(const char *, const struct utimbuf *) __NOEXCEPT;

__END_C_DECLS
