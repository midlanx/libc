// <ftw.h>: LLVM libc 22.1.8 no lo trae. Sólo los tipos y constantes: Mesa lo incluye
// (util/disk_cache.c) pero en lo que MidlandUI compila no llama a nftw.
//
// nftw está declarada pero NO implementada: si alguien la usa, el link falla con "undefined
// symbol: nftw". Es a propósito: falla ruidoso en vez de una implementación a medias.
#pragma once

#include <__llvm-libc-common.h>
#include <sys/stat.h>

struct FTW {
  int base;
  int level;
};

#define FTW_F 0
#define FTW_D 1
#define FTW_DNR 2
#define FTW_NS 3
#define FTW_SL 4
#define FTW_DP 5
#define FTW_SLN 6

#define FTW_PHYS 1
#define FTW_MOUNT 2
#define FTW_CHDIR 4
#define FTW_DEPTH 8

__BEGIN_C_DECLS

int nftw(const char *, int (*)(const char *, const struct stat *, int, struct FTW *), int, int);

__END_C_DECLS
