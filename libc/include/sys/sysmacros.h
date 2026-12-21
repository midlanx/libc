// <sys/sysmacros.h>: LLVM libc no lo trae.
#pragma once

#include <sys/types.h>

// Codificación de dev_t de Linux (la de glibc): major de 12 bits en [8,20) más los altos en
// [32,64); minor de 8 bits en [0,8) más los altos en [12,32).
static inline unsigned int gnu_dev_major(dev_t dev) {
  return (unsigned int)(((dev >> 8) & 0xfffU) | ((dev >> 32) & ~0xfffU));
}

static inline unsigned int gnu_dev_minor(dev_t dev) {
  return (unsigned int)((dev & 0xffU) | ((dev >> 12) & ~0xffU));
}

static inline dev_t gnu_dev_makedev(unsigned int major, unsigned int minor) {
  return ((dev_t)(major & 0xfffU) << 8) | ((dev_t)(major & ~0xfffU) << 32) |
         (dev_t)(minor & 0xffU) | ((dev_t)(minor & ~0xffU) << 12);
}

#define major(dev) gnu_dev_major(dev)
#define minor(dev) gnu_dev_minor(dev)
#define makedev(maj, min) gnu_dev_makedev(maj, min)
