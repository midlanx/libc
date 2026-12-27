// Overlay sobre el <math.h> de LLVM libc: agrega HUGE_VALL, que LLVM libc 22.1.8 no define
// (define HUGE_VAL y HUGE_VALF; C23 7.12 pide los tres; lo usa el runtime de Swift,
// stubs/Stubs.cpp), y declara las funciones long double de src/math/ld80 (msun de FreeBSD), que
// LLVM libc no tiene: las pide Float80 de Swift.
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <math.h>
#pragma clang diagnostic pop

#ifndef HUGE_VALL
#define HUGE_VALL __builtin_huge_vall()
#endif

// src/math/ld80 (msun de FreeBSD, ver su README.md).
__BEGIN_C_DECLS
long double sinl(long double) __NOEXCEPT;
long double cosl(long double) __NOEXCEPT;
long double expl(long double) __NOEXCEPT;
long double exp2l(long double) __NOEXCEPT;
long double expm1l(long double) __NOEXCEPT;
long double logl(long double) __NOEXCEPT;
long double log2l(long double) __NOEXCEPT;
long double log10l(long double) __NOEXCEPT;
long double log1pl(long double) __NOEXCEPT;
long double fmal(long double, long double, long double) __NOEXCEPT;

// Las double que LLVM libc 22.1.8 no tiene: Swift Foundation las reexporta. También de msun.
double acosh(double) __NOEXCEPT;
double asinh(double) __NOEXCEPT;
double atanh(double) __NOEXCEPT;
double cosh(double) __NOEXCEPT;
double sinh(double) __NOEXCEPT;
double tanh(double) __NOEXCEPT;
double erf(double) __NOEXCEPT;
double erfc(double) __NOEXCEPT;
double sinpi(double) __NOEXCEPT;             // C23; las usa tgamma
double cospi(double) __NOEXCEPT;
double tgamma(double) __NOEXCEPT;
double lgamma(double) __NOEXCEPT;            // deja el signo de gamma en signgam
double lgamma_r(double, int *) __NOEXCEPT;   // el signo, en su argumento: la que sirve con hilos
double j0(double) __NOEXCEPT;
double j1(double) __NOEXCEPT;
double jn(int, double) __NOEXCEPT;
double y0(double) __NOEXCEPT;
double y1(double) __NOEXCEPT;
double yn(int, double) __NOEXCEPT;
extern int signgam;
__END_C_DECLS
