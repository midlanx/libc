// <sys/param.h>: no es de C ni de POSIX, pero glibc y los BSD lo traen y mucho código Unix lo
// incluye. LLVM libc 22.1.8 no lo tiene. Lo pide libdispatch (os/generic_unix_base.h) por MIN,
// MAX, roundup, howmany y powerof2. Mismas definiciones que glibc (misc/sys/param.h).
#pragma once

#include <limits.h>

#define NBBY CHAR_BIT
#ifndef MAXPATHLEN
#define MAXPATHLEN PATH_MAX
#endif

#define setbit(a, i) ((a)[(i) / NBBY] |= 1 << ((i) % NBBY))
#define clrbit(a, i) ((a)[(i) / NBBY] &= ~(1 << ((i) % NBBY)))
#define isset(a, i) ((a)[(i) / NBBY] & (1 << ((i) % NBBY)))
#define isclr(a, i) (((a)[(i) / NBBY] & (1 << ((i) % NBBY))) == 0)

#ifndef howmany
#define howmany(x, y) (((x) + ((y) - 1)) / (y))
#endif
#define roundup(x, y) ((((x) + ((y) - 1)) / (y)) * (y))
#define powerof2(x) ((((x) - 1) & (x)) == 0)

#define MIN(a, b) (((a) < (b)) ? (a) : (b))
#define MAX(a, b) (((a) > (b)) ? (a) : (b))
