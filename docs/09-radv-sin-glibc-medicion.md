# Medición: qué le pide radv a la libc

- **Fecha:** 2026-11-08
- **Estado:** medido. Insumo para decidir cómo se conecta Mesa a la libc propia de MidlandUI.
- **Mesa:** submódulo en `mesa-26.2.6` (`8e87a503`), el mismo build que distribuye Fedora 44.
- **Reproducir:** `just radv` y `just radv-measure <libvulkan_radeon.so de Fedora>`.

## La pregunta

¿Cuánta libc necesita el driver Vulkan de AMD (`radv`) para correr, y de dónde sale esa necesidad?
El tamaño de la libc propia de MidlandUI se decide con este número.

## Resultados

| | radv de Fedora | radv mínimo (`just radv`) |
|---|---|---|
| Configuración | Todo: X11, Wayland, LLVM, SPIR-V Tools, display-info | Sólo Vulkan AMD, sin plataformas de ventanas, sin LLVM, sin GL |
| Librerías que necesita | 24 | **9**: `libdrm`, `libdrm_amdgpu`, `libelf`, `libz`, `libudev`, `libm`, `libstdc++`, `libgcc_s`, `libc` |
| Funciones de glibc | 221 | **213** |
| Runtime de C++ | 29 | 27 |
| Tamaño | 18 MB | 18 MB |

**Recortar el build saca 15 librerías, pero casi nada de libc (221 → 213).** La demanda de libc no
viene de X11, Wayland ni LLVM: viene del núcleo de Mesa. La comparación exacta tiene ruido: Fedora
compila con `_FORTIFY_SOURCE`, que cambia `printf` por `__printf_chk`. Por eso aparecen 25
funciones "nuevas" en el mínimo que son las mismas con su nombre normal.

### De dónde sale la demanda

Funciones de glibc distintas que pide cada parte de Mesa (*medido* con `nm -u` sobre los objetos
del build):

| Origen | Funciones | Qué es |
|---|---|---|
| `src/util` | **150** (64 sólo de acá) | La capa de sistema operativo de Mesa: archivos, cache en disco, debug, threads |
| `src/amd/vulkan` | 73 | El driver. Lo que más pide son herramientas de debug: volcado de cuelgues, RMV, RRA |
| `src/compiler/nir` | 60 | Mayormente matemática (`nir_constant_expressions`) |
| `src/amd/common` | 58 | Info de la GPU, debug, `ac_rtld` |
| `src/vulkan/runtime` | 39 | Runtime común de Vulkan |
| `src/vulkan/wsi` | 29 | Presentación, incluida `VK_KHR_display` (KMS directo) |
| `src/c11/impl` | 21 | Threads de C11 implementados sobre pthreads |

Por familia: 80 syscalls y varias, 37 stdio, 35 threads, 25 strings y memoria, 21 matemática,
9 internos de glibc, 4 de memoria dinámica y 2 de `dlopen`/TLS. Además tiene su propio segmento TLS.

### Las librerías que quedan

| Librería | Quién la usa | Nota |
|---|---|---|
| `libdrm`, `libdrm_amdgpu` | El winsys de radv | Envoltorios finos de ioctls. Mesa trae un wrap para compilarlas |
| `libelf` | `ac_rtld.c` (linker de binarios de shaders) | |
| `libz` | `compress.c` (cache de shaders en disco) | |
| `libudev` (systemd) | Sólo `wsi_common_display.c` | Detección de monitores conectados |
| `libstdc++`, `libgcc_s` (GNU) | ACO y partes en C++ | Se reemplazan por libc++, libc++abi y libunwind de LLVM |

## Hallazgos

1. **Mesa ya sabe mostrar directo con KMS.** `wsi_common_display.c` implementa `VK_KHR_display`:
   presentación Vulkan sin compositor. Se compila aunque no haya plataformas de ventanas.
2. **No hace falta el ABI de glibc, sólo su API.** Mesa se compila desde el fuente contra nuestros
   headers, así que los layouts y los nombres internos (`__*_chk`, `__isoc23_*`) los decidimos
   nosotros. Es la diferencia de fondo con el blob de NVIDIA, que exige el ABI exacto de glibc.
3. **La demanda está concentrada.** `src/util` y `src/c11` son la capa de sistema de Mesa. Mesa ya
   la porta a Windows y a Haiku, así que un port a la plataforma de MidlandUI tiene precedente.
4. **Una parte es prescindible.** Volcados de debug, RMV, RRA, `popen`, `system`, `syslog` y regex
   no hacen falta para dibujar. *Falta medir* cuánto baja el número sin ellos.

## ¿Cuánto de esto ya existe? LLVM libc

LLVM tiene su propia libc (`llvm-project/libc`), escrita en C++ moderno y pensada para ir con
libc++. Se cruzó su lista de funciones para x86_64 Linux (`libc/config/linux/x86_64/entrypoints.txt`,
tag `llvmorg-22.1.8`, la misma versión que el clang instalado) contra lo que piden radv y el
runtime mínimo de Swift. Los internos de glibc (`__*_chk`, `__isoc23_*`) y los alias `*64` se
normalizaron, porque desaparecen al compilar contra headers propios.

| | Funciones públicas | Ya en LLVM libc |
|---|---|---|
| radv mínimo | 206 | 164 (79%) |
| Runtime mínimo de Swift | 200 | 159 (79%) |
| **Unión** | **305** | **230 (75%)** |

De las 230, 82 están sólo en el modo *full build* (LLVM libc como la libc del proceso, no como
capa sobre glibc).

Las 75 que faltan, agrupadas:

- **Envoltorios finos de primitivas del kernel:** `eventfd*`, `timerfd_*`, `signalfd`,
  `inotify_*`, `clone`, `flock`, `process_vm_readv`, `getsockopt`, `clock_getres`,
  `clock_nanosleep`. Son justo las primitivas que MidlandUI quiere exponer.
- **Sincronización:** `pthread_cond_*`, `sem_*`, `pthread_kill`, `pthread_sigmask`, afinidad y
  prioridad. Van sobre `futex`.
- **Matemática `long double`:** `sinl`, `cosl`, `logl`, `expl`…
- **Debug y utilidades de Mesa que no hacen falta para dibujar:** `popen`, `system`, `syslog`,
  `regcomp`/`regexec`, `getpwuid_r`, `open_memstream`.
- **Otras:** `dl_iterate_phdr`, `realpath`, `mkstemp`, `posix_memalign`, `malloc_usable_size`…

*No medido:* que lo que figura en la lista tenga calidad de producción. Estar en `entrypoints.txt`
dice que existe para el target, no que esté probado contra Mesa.

## Lo que no cubre

- El runtime de Swift (211 funciones, medido aparte sobre `swift-lang-runtime` 6.3.2).
- Anv (Intel) y NVK (NVIDIA): se miden igual cambiando `-Dvulkan-drivers`.
- Que el driver efectivamente dibuje. Esto mide lo que pide al enlazar, no lo que usa en ejecución.
