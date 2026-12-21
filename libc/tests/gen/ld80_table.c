// Generador de libc/tests/ld80_table.h: entradas y resultados correctamente redondeados a long
// double (x87, 64 bits de mantisa) de las 8 funciones de libc/src/math/ld80, con MPFR del host.
//
// Es una herramienta del HOST que se corre una vez (MPFR no entra en el binario ni en la suite):
//   clang -O2 libc/tests/gen/ld80_table.c -o /tmp/ld80_table -l:libmpfr.so.6 -l:libgmp.so.10 -lm
//   /tmp/ld80_table > libc/tests/ld80_table.h
// En Fedora no hay mpfr-devel instalado: los prototipos de MPFR 4.x se declaran a mano abajo.
// Entradas deterministas (semilla fija), 2000 por función, con los casos difíciles del PoC del
// #35: sin/cos con argumentos grandes y cerca de múltiplos de pi; exp con resultados subnormales y
// cerca del overflow; log cerca de 1 y con entradas subnormales; fma con cancelación y productos
// subnormales.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct { long prec; int sign; long exp; void *d; } mpfr_struct;
typedef mpfr_struct mpfr_t[1];
typedef mpfr_struct *mpfr_ptr;
typedef const mpfr_struct *mpfr_srcptr;
enum { RNDN = 0 };
extern void mpfr_init2(mpfr_ptr, long);
extern void mpfr_clear(mpfr_ptr);
extern int mpfr_set_ld(mpfr_ptr, long double, int);
extern long double mpfr_get_ld(mpfr_srcptr, int);
extern int mpfr_sin(mpfr_ptr, mpfr_srcptr, int);
extern int mpfr_cos(mpfr_ptr, mpfr_srcptr, int);
extern int mpfr_exp(mpfr_ptr, mpfr_srcptr, int);
extern int mpfr_exp2(mpfr_ptr, mpfr_srcptr, int);
extern int mpfr_log(mpfr_ptr, mpfr_srcptr, int);
extern int mpfr_log2(mpfr_ptr, mpfr_srcptr, int);
extern int mpfr_log10(mpfr_ptr, mpfr_srcptr, int);
extern int mpfr_expm1(mpfr_ptr, mpfr_srcptr, int);
extern int mpfr_log1p(mpfr_ptr, mpfr_srcptr, int);
extern int mpfr_fma(mpfr_ptr, mpfr_srcptr, mpfr_srcptr, mpfr_srcptr, int);
extern int mpfr_set_emin(long);
extern int mpfr_set_emax(long);
extern int mpfr_check_range(mpfr_ptr, int, int);
extern int mpfr_subnormalize(mpfr_ptr, int, int);
extern const char *mpfr_get_version(void);

static uint64_t rng = 0x4d69646c616e6455ull; // "MidlandU"
static uint64_t next(void) {
  rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
  return rng;
}
static long double uni(long double a, long double b) { // uniforme en [a, b)
  return a + (b - a) * (long double)(next() >> 11) / (long double)(1ull << 53);
}
static long double logu(long double a, long double b) { // log-uniforme en [a, b), a > 0
  return expl(uni(logl(a), logl(b)));
}
static long double sgn(long double x) { return (next() & 1) ? -x : x; }

typedef int (*f1)(mpfr_ptr, mpfr_srcptr, int);

// Correctamente redondeado a long double (64 bits, rango de exponentes x87 con subnormales).
static long double cr1(f1 fn, long double x) {
  mpfr_t a, r;
  mpfr_init2(a, 64); mpfr_init2(r, 64);
  mpfr_set_ld(a, x, RNDN);
  int t = fn(r, a, RNDN);
  t = mpfr_check_range(r, t, RNDN);
  mpfr_subnormalize(r, t, RNDN);
  long double y = mpfr_get_ld(r, RNDN);
  mpfr_clear(a); mpfr_clear(r);
  return y;
}
static long double cr_fma(long double x, long double y, long double z) {
  mpfr_t a, b, c, r;
  mpfr_init2(a, 64); mpfr_init2(b, 64); mpfr_init2(c, 64); mpfr_init2(r, 64);
  mpfr_set_ld(a, x, RNDN); mpfr_set_ld(b, y, RNDN); mpfr_set_ld(c, z, RNDN);
  int t = mpfr_fma(r, a, b, c, RNDN);
  t = mpfr_check_range(r, t, RNDN);
  mpfr_subnormalize(r, t, RNDN);
  long double v = mpfr_get_ld(r, RNDN);
  mpfr_clear(a); mpfr_clear(b); mpfr_clear(c); mpfr_clear(r);
  return v;
}

static void put(long double x) { // los 10 bytes del long double: mantisa y signo+exponente
  uint64_t m; uint16_t se;
  memcpy(&m, &x, 8); memcpy(&se, (char *)&x + 8, 2);
  printf("{0x%016llxull, 0x%04x}", (unsigned long long)m, se);
}

enum { N = 2000 };

static void table1(const char *name, f1 fn, long double (*gen)(int)) {
  printf("static const struct ld80_case1 t_%s[%d] = {\n", name, N);
  for (int i = 0; i < N; i++) {
    long double x = gen(i), y = cr1(fn, x);
    printf("  {"); put(x); printf(", "); put(y); printf("},\n");
  }
  printf("};\n\n");
}

static const long double PI_L = 3.14159265358979323846264338327950288L;
static long double g_sincos(int i) {
  switch (i % 5) {
  case 0: return uni(-PI_L, PI_L);
  case 1: return sgn(uni(0, 1000));
  case 2: return sgn(logu(1e6L, 1e18L));                       // grandes
  case 3: return sgn((long double)(next() % 100000 + 1) * PI_L); // cerca de múltiplos de pi
  default: return sgn(logu(1e-4000L, 1e-3L));                    // chicos
  }
}
static long double g_exp(int i) {
  switch (i % 4) {
  case 0: return uni(-10, 10);
  case 1: return uni(-11400, -11300); // resultados subnormales (e^-11355 ≈ 2^-16382)
  case 2: return uni(11300, 11356);   // cerca del overflow (ln(LDBL_MAX) ≈ 11356.52)
  default: return sgn(logu(1e-30L, 1e3L));
  }
}
static long double g_exp2(int i) {
  switch (i % 4) {
  case 0: return uni(-10, 10);
  case 1: return uni(-16445, -16380); // subnormales
  case 2: return uni(16300, 16384);   // cerca del overflow
  default: return sgn(logu(1e-30L, 1e3L));
  }
}
static long double g_log(int i) {
  switch (i % 4) {
  case 0: return logu(1e-30L, 1e30L);
  case 1: return 1 + sgn(logu(1e-19L, 1e-2L)); // cerca de 1
  case 2: return logu(3.6e-4951L, 3e-4932L);  // subnormales
  default: return logu(1e4000L, 1e4932L);
  }
}
// expm1l y log1pl: lo que importa es cerca de 0, donde exp(x) - 1 y log(1 + x) pierden todo.
static long double g_expm1(int i) {
  switch (i % 4) {
  case 0: return sgn(logu(1e-4900L, 1e-20L)); // chicos y subnormales: expm1(x) ≈ x
  case 1: return sgn(logu(1e-20L, 1.0L));      // la zona de cancelación
  case 2: return uni(-60, 60);
  default: return i % 8 < 4 ? uni(-11400, -50) : uni(11300, 11356); // → -1 y cerca del overflow
  }
}
static long double g_log1p(int i) {
  switch (i % 4) {
  case 0: return sgn(logu(1e-4900L, 1e-20L)); // chicos y subnormales: log1p(x) ≈ x
  case 1: return sgn(logu(1e-20L, 0.5L));      // la zona de cancelación
  case 2: return -1 + logu(1e-19L, 0.5L);      // cerca de -1
  default: return logu(1, 1e4932L);
  }
}

static long double g_fma(int i, long double *b, long double *c) {
  long double a;
  switch (i % 4) {
  case 0: a = uni(-2, 2); *b = uni(-2, 2); *c = uni(-2, 2); break;
  case 1: a = sgn(logu(1e-15L, 1e15L)); *b = sgn(logu(1e-15L, 1e15L)); *c = sgn(logu(1e-15L, 1e15L)); break;
  case 2: { // cancelación: c ≈ -a*b
    a = uni(1, 2); *b = uni(1, 2);
    long double p = a * *b;
    *c = -p + p * uni(-1e-18L, 1e-18L);
    break;
  }
  default: // producto subnormal
    a = sgn(logu(1e-2500L, 1e-2400L)); *b = sgn(logu(1e-2500L, 1e-2400L)); *c = sgn(logu(1e-4940L, 1e-4935L));
  }
  return a;
}

int main(void) {
  mpfr_set_emin(-16444); // el subnormal más chico de x87 es 2^-16445 = 0.5 · 2^-16444
  mpfr_set_emax(16384);
  printf("// GENERADO por libc/tests/gen/ld80_table.c con MPFR %s: no editar a mano.\n", mpfr_get_version());
  printf("// %d casos por función; resultado correctamente redondeado (round-to-nearest).\n\n", N);
  printf("#pragma once\n#include <stdint.h>\n\n");
  printf("struct ld80_bits { uint64_t m; uint16_t se; };\n");
  printf("struct ld80_case1 { struct ld80_bits in, out; };\n");
  printf("struct ld80_case3 { struct ld80_bits a, b, c, out; };\n\n");
  table1("sinl", mpfr_sin, g_sincos);
  table1("cosl", mpfr_cos, g_sincos);
  table1("expl", mpfr_exp, g_exp);
  table1("exp2l", mpfr_exp2, g_exp2);
  table1("logl", mpfr_log, g_log);
  table1("log2l", mpfr_log2, g_log);
  table1("log10l", mpfr_log10, g_log);
  printf("static const struct ld80_case3 t_fmal[%d] = {\n", N);
  for (int i = 0; i < N; i++) {
    long double b, c, a = g_fma(i, &b, &c), r = cr_fma(a, b, c);
    printf("  {"); put(a); printf(", "); put(b); printf(", "); put(c); printf(", "); put(r); printf("},\n");
  }
  printf("};\n\n");
  // Al final, para no cambiar la secuencia del generador de las tablas de arriba.
  table1("expm1l", mpfr_expm1, g_expm1);
  table1("log1pl", mpfr_log1p, g_log1p);
  return 0;
}
