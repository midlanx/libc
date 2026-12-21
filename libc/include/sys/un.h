// <sys/un.h>: LLVM libc 22.1.8 define struct sockaddr_un (llvm-libc-types) pero no trae el
// header. Se reusa esa definición para que coincida con la de <sys/socket.h> de LLVM, y no la de
// <linux/un.h>, que chocaría con ella.
#pragma once

#include <stddef.h>
#include <string.h>

#include <llvm-libc-types/struct_sockaddr_un.h>

#define SUN_LEN(ptr) (offsetof(struct sockaddr_un, sun_path) + strlen((ptr)->sun_path))
