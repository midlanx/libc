// La tabla del kernel de uapi_copias.def: sólo con los headers del kernel (UAPI instalada), sin los de la libc.
#include <stddef.h>

#include <asm/signal.h>
#include <linux/byteorder/little_endian.h>
#include <linux/elf.h>
#include <linux/resource.h>
#include <linux/stddef.h>
#include <linux/time.h>
#include <linux/time_types.h>

#include "uapi_copias.h"

#define PAR(n, l, k) {#n, (long long)(k)},
const struct par kernel_pares[] = {
#include "uapi_copias.def"
};
#undef PAR
const unsigned kernel_pares_n = sizeof kernel_pares / sizeof kernel_pares[0];
