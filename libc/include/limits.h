
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <limits.h>
#pragma clang diagnostic pop

// LLVM libc no define PATH_MAX ni NAME_MAX: salen del UAPI (linux/limits.h), igual que el resto de sus límites
// (ARG_MAX, PIPE_BUF, LINK_MAX…).
#include <linux/limits.h>
