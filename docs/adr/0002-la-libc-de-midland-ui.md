# ADR 0002 — La libc de MidlandUI

- **Fecha:** 2026-11-08
- **Estado:** aceptado
- **Evidencia:** [`docs/09-radv-sin-glibc-medicion.md`](../09-radv-sin-glibc-medicion.md) — medido
  sobre Mesa 26.2.6, Swift 6.3.2 y LLVM libc 22.1.8
- **Contexto general:** [`docs/08-midland-ui-analisis.md`](../08-midland-ui-analisis.md)

---

## Contexto

MidlandUI corre sobre cualquier distro usando sólo el kernel. La regla es **sin glibc**, no "sin
libc": Mesa (el driver Vulkan), libc++ y el runtime de Swift necesitan una libc, y la traemos
nosotros.

Medido: radv y el runtime mínimo de Swift piden entre los dos **305 funciones públicas** de libc.
No hace falta el ABI de glibc, sólo la API: todo se compila desde el fuente contra nuestros headers.

## Decisión

1. **Base: LLVM libc en modo *full build*.** Ya implementa 230 de las 305 (75%), está pensada para
   libc++ y tiene tests serios. No se rehace lo que existe. Se compila con su propio sistema
   (CMake), porque es el único que soporta. Se trae como submódulo fijado en `llvmorg-22.1.8`, la
   misma versión que el clang del host.
2. **Lo que falta, en C23 propio, con Meson**, tests y sanitizers. Son ~75 funciones: envoltorios
   de primitivas del kernel (`eventfd`, `timerfd`, `signalfd`, `inotify`…), sincronización sobre
   `futex` (`pthread_cond_*`, `sem_*`), matemática `long double` y otras.
3. **Mesa se conecta además por un port de su capa de sistema** (`src/util`, `src/c11`), para que
   lo específico de Mesa (archivos, threads, cache, debug) vaya directo a nuestra capa y no pase
   por POSIX. Las utilidades de debug que no hacen falta para dibujar se sacan.
4. **Reemplazo progresivo.** Con todo funcionando y una suite de tests que lo cubra, se van
   sacando piezas de LLVM libc hacia C23 o Rust, una por vez, con la suite como red. Rust envuelve
   lo que tenga sentido envolver; se decide pieza por pieza, no de antemano.

## Consecuencias

- Hay tres sistemas de build: CMake (LLVM libc, ajeno), Meson (nuestro C23) y Cargo (Rust). Cada
  uno queda detrás de una receta del `justfile`.
- El primer hito es chico y verificable: un binario C23 estático, enlazado contra LLVM libc, que
  corre en este Fedora sin tocar glibc (`readelf` sin `PT_INTERP` ni `NEEDED`).
- El hito grande es radv compilado contra esta libc.
- Si LLVM libc no aguanta a Mesa en algún punto, se cubre con C23 propio. No se vuelve a glibc.

## Alternativas descartadas

- **Todo propio en C23:** 305 funciones en vez de 75, rehaciendo lo que ya existe y está testeado.
- **musl:** es otra libc completa ajena, sin el vínculo con libc++ y LLVM que tiene LLVM libc.
- **glibc de la distro:** es justamente lo que MidlandUI existe para evitar.
