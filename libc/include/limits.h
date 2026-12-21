
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <limits.h>
#pragma clang diagnostic pop

// LLVM libc no define PATH_MAX ni NAME_MAX. Valores de Linux (include/uapi/linux/limits.h).
#ifndef PATH_MAX
#define PATH_MAX 4096
#endif
#ifndef NAME_MAX
#define NAME_MAX 255
#endif
