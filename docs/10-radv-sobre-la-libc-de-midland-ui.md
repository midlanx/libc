# radv sobre la libc de MidlandUI

- **Fecha:** 2026-11-08
- **Estado:** medido. El driver Vulkan de AMD corre enlazado estático sobre nuestra libc, sin
  glibc y sin loader de Vulkan, y reconoce la GPU real.
- **Decisión que lo enmarca:** [ADR 0002](adr/0002-la-libc-de-midland-ui.md). Medición previa:
  [`09`](09-radv-sin-glibc-medicion.md).
- **Reproducir:** `just llvm-libc libcxx libc radv-smoke`.

## Resultado

```
$ build/radv-smoke/vk_smoke            # fuera del sandbox, con /dev/dri
vkCreateInstance: ok (radv, sin loader, sin glibc)
vkEnumeratePhysicalDevices: 0, 1 GPU(s)
  [0] AMD Radeon 780M Graphics (RADV PHOENIX) · Vulkan 1.4.354 · driver 0x6802006
vkDestroyInstance: ok
```

| | |
|---|---|
| Binario | 20.731.784 bytes (19 MB), estático, sin `PT_INTERP`, sin `PT_DYNAMIC`, sin `NEEDED` |
| Driver | Mesa 26.2.6, radv entero (ACO, NIR, SPIR-V, WSI de KMS directo), con 5 parches |
| Loader de Vulkan | Ninguno: se llama a `vk_icdGetInstanceProcAddr` del driver |
| GPU | AMD Radeon 780M (Phoenix), vía `/dev/dri/renderD128` |

**No está probado todavía:** compilar un shader, dibujar, ni presentar en pantalla. Esto prueba que
el driver entero enlaza, arranca, habla con el kernel (`amdgpu`) y describe el hardware.

## La pila

```
vk_smoke (C23)
  └─ radv  (Mesa 26.2.6 + patches/mesa/, estático)
       ├─ libdrm, libdrm_amdgpu, zlib       (wraps de Mesa, estáticos)
       ├─ libc++ · libc++abi · libunwind    (LLVM 22.1.8, estáticos, hardening "fast")
       ├─ libmidland-c.a                    (libc/: nuestro C23, 83 funciones, 21 tests)
       ├─ LLVM libc 22.1.8 (full build) + Scudo (malloc) + compiler-rt builtins
       └─ UAPI del kernel fijado (headers_install del submódulo)
  └─ kernel de Linux (lo único que se usa de la máquina)
```

**Estático por obligación, no por elección:** LLVM libc todavía no soporta linking dinámico
(`libc/docs/full_host_build.rst`), así que `libvulkan_radeon.so` no puede existir. `just
radv-smoke` toma de ninja la línea exacta con la que Mesa enlazaría el `.so` y la convierte en la de
un ejecutable. La pregunta abierta de "estático o dinámico" (ADR 0002) queda contestada por ahora
por el hecho, no por diseño.

## Lo que encontramos en LLVM libc 22.1.8

Lo más valioso de este trabajo. Varias son fallas **silenciosas**: compilan, enlazan y fallan en
ejecución sin decir nada.

| Qué | Efecto | Qué hicimos |
|---|---|---|
| `dladdr` es un stub que devuelve `-1` | Distinto de 0 es "éxito": el que llama usa un `Dl_info` sin llenar. Hacía fallar a radv con `VK_ERROR_INITIALIZATION_FAILED` | Implementado de verdad para estáticos (`AT_EXECFN` + program headers) |
| `thrd_success` vale 4 | Legal en C11, pero glibc, musl, bionic y Mesa asumen 0 | Parche a Mesa (5 lugares) |
| `getenv` lee una copia tomada al arrancar, no `environ` | Un `setenv` es invisible para `getenv` | `getenv`/`setenv`/`unsetenv` propios |
| `sysconf` sólo conoce `_SC_PAGESIZE`; el resto devuelve 0 sin errno | `_SC_NPROCESSORS_ONLN` = 0 CPUs | `sysconf` propio |
| `sysconf` declarado `int`, implementado `long` | Trunca valores grandes | Overlay con la declaración correcta |
| `fopen` rechaza el modo `"e"` (close-on-exec) | `EINVAL` en ejecución | Anotado; Mesa no lo usa en lo que compilamos |
| Mutex sin recursivos, sin `trylock` ni `timedlock` (`TODO` en el fuente) | `std::recursive_mutex` imposible | Mutex propios sobre futex |
| Sin `pthread_cond_*`; `cnd_*` sin espera con timeout | `std::condition_variable` imposible | Variables de condición propias sobre futex |
| `pthread_t` es un struct | El backend pthread de libc++ lo compara con `<` | Backend de threads externo para libc++ |
| `mtx_destroy` declarado `int mtx_destroy(void)` | Header roto | Overlay |
| `timerisset` con `;` de más | Macro rota | Anotado |
| `aligned_alloc` (de Scudo, en `libc.a`) exige que el tamaño sea múltiplo de la alineación: regla de C11, que C17 sacó (DR 460) | `aligned_alloc(16,20)` → `nullptr`, `EINVAL`. No es silenciosa, pero un `GlobalAlloc` de Rust la reporta como "memory allocation of 20 bytes failed". libc++ y Mesa no pegan (libc++ redondea, Mesa usa `posix_memalign`) | **Abierto, decide William** (opciones en el doc 12 §4). Hoy `midland-rt` redondea |
| `setlocale(cat, NULL)` (la consulta estándar) arma un `string_view` con NULL; `newlocale` compara la máscara con `LC_ALL`; `uselocale` devuelve el nuevo y empieza en 0 | SIGSEGV en `strlen(NULL)` al consultar el locale (HarfBuzz lo hace, doc 16); `newlocale(LC_ALL_MASK, "C", 0)` da 0; `old = uselocale(c); uselocale(old)` no restaura | `setlocale`, `newlocale`, `uselocale`, `duplocale` y `freelocale` propios (`src/locale.c`), sólo "C" como LLVM libc; test `locale` |
| `WIFSIGNALED` da verdadero para un proceso parado (estado con `0x7f` en los bits bajos): la macro es `((WTERMSIG(status) + 1) >= 2)`, con `WTERMSIG` = `s & 0x7f` (`llvm-libc-macros/linux/sys-wait-macros.h:18`); glibc da falso | Un `waitpid` que ve un proceso parado (por ejemplo con `PTRACE_EVENT_STOP`) lo toma por muerto por una señal. Lo midió Plataforma (`docs/medidas/rfc/midland-vk-arranque.txt`) | Overlay `libc/include/sys/wait.h`: `WIFSIGNALED` con los 7 bits bajos más uno, de nuevo en 7 bits, `>= 2`, evaluando el argumento una vez; test `wait_macros`, con estados armados a mano y un hijo real parado y matado. Con el overlay, 0 diferencias en los 65536 estados de 16 bits; con LLVM pura, 512 (`docs/medidas/rfc/midland-tsd-auditoria.txt`) |
| Los destructores de `pthread_key` corren **una sola pasada** al terminar un thread (`thread.cpp:156-164`). POSIX los repite mientras quede un valor no nulo, hasta `PTHREAD_DESTRUCTOR_ITERATIONS` (4) | Scudo vuelve a poner su valor en las primeras pasadas y recién en la última devuelve el cache del thread (`tsd_exclusive.h:183-197`). Con una sola pasada, su lista global queda apuntando al TLS del thread muerto. **SIGSEGV en 20/20** en el primer `malloc` del principal después de un thread que usó `malloc`; si el siguiente es otro thread, el kernel le da la misma dirección de TLS (medido) y, por `list.h:300-311`, la lista quedaría apuntándose a sí misma en silencio (inferencia, sin medir). Un repro en C anterior "no fallaba" porque clang borraba el `malloc` sin uso (`docs/medidas/rfc/midland-scudo-tsd.txt`) | `pthread_key_*` y `tss_*` propios, en Rust (`libc/rt`; antes en C23, `src/tsd.c`), con hasta 4 pasadas, enganchados al fin del thread por `__cxa_thread_atexit_impl`. El recorrido se vuelve a registrar si un destructor `thread_local` anterior pone un valor, incluido el primer `malloc` tardío de un thread (lo encontró la auditoría de midlandUI2: la primera versión no lo cubría). `create` y `delete` van bajo un lock. Test `tsd`, de 10 partes, cada una corrible sola; el control con LLVM pura falla en 7 de las 8 primeras. La parte 10 (un valor puesto en un `atexit` o en un destructor estático después de `exit()`, el arreglo Q1) tiene su control, `tsd_control_q1`: la isla sin ese arreglo se cuelga, y el control lo exige (COLGADO a los 5 s) (`docs/medidas/rfc/midland-tsd-auditoria.txt`) |
| `exit()` corre los destructores de `pthread_key` (`exit.cpp:35-39` → `__cxa_thread_finalize` → `thread.cpp:156-166`). POSIX dice que no | El destructor de libdispatch aborta: Swift Concurrency muere con SIGILL al salir | `exit()` propio, en Rust (`libc/rt`): destructores `thread_local` de C++ del thread que llama, `__cxa_finalize`, vaciar `stdout` y `stderr`, y `exit_group`, sin los de `pthread_key`. Se define también el nombre interno con el que lo llama el `crt1` de LLVM; si una versión nueva lo cambia, lld falla por símbolo duplicado; test `tsd` |
| `WIFSTOPPED` es `(s & 0x7f) == 0x7f`: con un proceso continuado (`0xffff`, `WIFCONTINUED`) da verdadero | Un `waitpid` con `WCONTINUED` toma el proceso continuado por parado. Lo encontró el test `wait_macros` | En el mismo overlay: el byte bajo entero, `(s & 0xff) == 0x7f` |
| `exit()` no vacía los streams (C11 7.22.4.4 y POSIX lo exigen), y `fflush(NULL)` desreferencia el puntero: no hay lista de streams abiertos (`stdio/generic/fflush.cpp`) | Un `printf` sin `\n` antes de `exit` se pierde (0 B, medido) y lo escrito en un `fopen` sin `fclose` también. Lo encontró la auditoría de midlandUI2 | Parches de midland-libc a LLVM libc (anexo C.15 del RFC 0001; William, 2026-12-01): `libc/patches/llvm/0003` lleva la lista de los `FILE` abiertos (`fopen`, `fdopen`, `fopencookie`) con su propio lock; `fflush(NULL)` vacía todos, y el gancho `__llvm_libc_stdio_exit` los vacía al salir sin esperar el lock de otro hilo. Lo llaman el `exit()` de la isla y el de LLVM (`0004`). Tests `stdio_exit`, `stdio_exit_llvm`, `stdio_fflush_null` y `tsd` parte 9 |
| El lock del `FILE` no es recursivo (`file.h:160`; `Mutex` sin dueño ni cuenta, `unix_mutex.h:21`, "TODO") | `flockfile` y después cualquier función del stdio en el mismo hilo se cuelga (el `print` de Swift sin `patches/swift/0004` de core/swift, rc 124) | Parches `libc/patches/llvm/0001` (el `Mutex` recursivo: dueño por la dirección de una variable `thread_local`, que vale también en los hilos de Midland, y cuenta) y `0002` (el `File` con `recursive=true`). Tests `stdio_lock` y `hilos` caso 21 |
| `pthread_key_delete` no invalida los valores: si la clave se vuelve a crear en el mismo lugar, `getspecific` devuelve el valor viejo (POSIX: tiene que ser NULL en todos los threads). `tss_delete` no devuelve `thrd_success` | Valores fantasma después de borrar una clave | Las propias de `libc/rt` (Rust) (un número de secuencia por clave); test `tsd` partes 3 y 4 |
| `pthread_exit(v)` no deja `v` donde lo lee el join. `pthread_exit` llama a `thread_exit` (`pthread/pthread_exit.cpp:22-24`), que pasa `v` como código de `SYS_exit` (`linux/thread.cpp:515`). `join` lee `attrib->retval` (`linux/thread.cpp:342-348`), que sólo se llena cuando la función del hilo vuelve (186-193) | `pthread_join` no devuelve el valor de `pthread_exit`, y lo pierde sin error. Medido: test `hilos`, caso 10, en un hilo de LLVM, con la isla y con LLVM pura | **No se arregla:** es de los hilos de LLVM. En un hilo de Midland, `pthread_exit` aborta (contrato del gancho v2 §4). Queda como falla conocida en `hilos` (caso 10 en llvm: esperado F) |
| Al terminar un hilo de LLVM, `call()` del gestor de `thread_local` vuelve con su mutex tomado (`thread.cpp:125-134`), y recién después corren los destructores de `pthread_key`, en una sola pasada (156-163) | Un destructor de `pthread_key` que registra un `thread_local` de C++ (`__cxa_thread_atexit_impl`) traba el hilo para siempre. Medido: `hilos`, caso 19, con LLVM pura; el hilo queda en estado S, con 0 de CPU, hasta el SIGALRM. *Inferencia:* que sea ese mutex. Es coherente con el caso 16, que mide que `call()` lo deja tomado. POSIX y glibc repiten las rondas | La isla (`libc/rt`) hace su propio fin de hilo: alterna las rondas de TSD y de `thread_local` hasta `MAX_RUNS = 64` por hilo. `hilos`, caso 19, da A en hilos de LLVM; en hilos de Midland no se prueba, y el registro tardío por `__cxa_thread_atexit` avisa (caso 18); el control con LLVM pura da T |
| Sin `dl_iterate_phdr`, `rewind`, `connect`, `listen`, `accept`, `fstatat`, `rewinddir`, `PT_GNU_*`, `SOCK_CLOEXEC`, `MSG_NOSIGNAL` | No compila | Implementado u overlay |

## Nuestra parte C23 (`libc/`)

83 funciones públicas en ~1.700 líneas, 32 headers (overlays con `#include_next` o nuevos), 21
tests contra el kernel real. Todo va directo a syscalls salvo lo que tiene sentido apoyar en LLVM
libc (stdio, `posix_spawn`, `fopencookie`).

| Área | Qué |
|---|---|
| Threads (sobre futex) | `pthread_mutex_*` (normal, recursivo, errorcheck, trylock, timedlock), `pthread_cond_*`, `mtx_*`, `cnd_*`, `thrd_sleep`, `thrd_yield` |
| Primitivas del kernel | `eventfd`, `inotify`, `flock`, `memfd_create`, `posix_fallocate`, `pthread_sigmask`, `pthread_getcpuclockid`, sockets (`connect`, `listen`, `accept4`) |
| Proceso y entorno | `getenv`/`setenv`/`unsetenv`, `sysconf`, `getegid`, prioridades, `sched_getcpu`, `realpath`, `mkstemp`/`mkostemps`, `random` |
| Archivos | directorios propios sobre `getdents64` (`opendir`, `fdopendir`, `readdir`, `rewinddir`), `fstatat` sobre `statx`, `mknod`, `utime`, `rewind`, `getline` |
| Carga | `dl_iterate_phdr`, `dladdr` para estáticos |
| Otros | `open_memstream`, `popen`/`pclose`/`system` (sobre `posix_spawn`), `syslog` real sobre `/dev/log`, `getpwuid_r` sobre `/etc/passwd` (sin NSS) |

Para libc++: `libc/include/__external_threading` es una copia del backend pthread de libc++ con
un solo cambio (el id de thread), porque `pthread_t` de LLVM libc es un struct.

## El port de Mesa (`patches/mesa/`)

Cinco parches chicos, versionados en el repo y aplicados por `just radv-midland` de forma
idempotente. Todos corrigen portabilidad real, no son atajos para nuestra libc:

| Parche | Qué corrige |
|---|---|
| `0001` | `VK_KHR_display` mataba sus threads con cancelación asíncrona. El hotplug thread podía morir con `wait_mutex` y `connectors_mutex` tomados. Ahora se detienen con un `eventfd` |
| `0002` | Sin `<regex.h>`, usar el stub que Mesa ya tiene para Windows |
| `0003` | `thrd_t` es opaco en C11: `if (!thread)` no es portable. Flags explícitos |
| `0004` | Confiar en los threads C11 de la libc también con LLVM libc (antes sólo Android) |
| `0005` | `thrd_success` no tiene por qué valer 0 |

## Pendiente

- **Dibujar y presentar:** compilar un shader, enviar trabajo a la GPU y llevar la imagen a la
  pantalla por KMS (`VK_KHR_display` o dma-buf).
- **`amdgpu.ids`:** libdrm lo busca en `/usr/local/share/libdrm` (el prefix del wrap). Sólo se
  usa para el nombre comercial; hay que fijarlo.
- **Hotplug de monitores:** Mesa lo hace con libudev (systemd), que no tenemos. Hay que hacerlo
  directo con el netlink de uevents del kernel.
- **`pthread_getcpuclockid` de otro thread** lee un campo privado de LLVM libc por offset. Tiene
  un test que falla si el layout cambia; radv no lo usa.
- **Tests de sockets:** el sandbox de Claude Code prohíbe AF_UNIX, ahí se reportan como SKIP. Se
  verificaron fuera del sandbox.
