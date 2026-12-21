
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <sched.h>
#pragma clang diagnostic pop

__BEGIN_C_DECLS

int sched_getcpu(void) __NOEXCEPT;

__END_C_DECLS
