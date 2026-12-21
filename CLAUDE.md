# midlanx/libc

**midlanx-libc**, la libc de la isla: la que necesitan Mesa, libc++ y el runtime de Swift, que el código de Midland
en Rust no usa (habla con el kernel por `midland-uapi` y `midlanx-core`). Es:
- **LLVM libc 22.1.8** en full build, con **Scudo** como malloc (el heap de la isla), desde el tarball firmado del
  release de LLVM y con los parches numerados de `libc/patches/llvm/`, que se aplican sobre la copia extraída
  (`build/llvm-src`);
- **libmidland-c** (`libc/`): lo que a LLVM libc le falta o hace mal, en C23 (`libc/src`, `libc/include`) y en
  Rust (`libc/rt`: los datos por hilo, `exit` y la salida de `print`);
- **libc++, libc++abi y libunwind** de LLVM sobre ella, y los builtins de compiler-rt.

Vino de `langs/c` (antes `core/libc`) de GitLab el 2026-12-20, sin la historia (William: "el 1 y sin conservar
historia"), con los cambios que no estaban commiteados allá (la separación de Swift). **Swift** (el runtime 6.3.3,
el puente Swift–Rust y `midland-swift-exec`) vive en su propio repo desde el 2026-12-02; todavía en GitLab
(`langs/swift`).

**Hoy todo se enlaza estático porque LLVM libc no soporta linking dinámico.** Es una limitación de LLVM libc, no
una decisión de diseño de Midland: si Midland va a tener librerías del sistema dinámicas (como los frameworks de
macOS, que se actualizan con el sistema y no con cada app) está sin decidir. No asumir que Midland es todo estático.

## De quién depende y quién depende de él

**Sin submódulos.** Lo de afuera entra fijado por versión y hash:
- **LLVM 22.1.8**: el tarball del release (`llvm-project-22.1.8.src.tar.xz`, 159 MiB) a `build/dl`, con el sha256
  fijado en el `justfile` (`llvm_sha256`) y la firma GPG del release verificada contra la llave fijada
  (`llvm_key`, Douglas Yung), en un keyring temporal. Es exactamente el tag `llvmorg-22.1.8`, el mismo commit que
  fijaba el submódulo de GitLab (`ca7933e`); `libc/`, `compiler-rt/`, `runtimes/` y `libcxx/` del tarball son
  iguales a los del submódulo (medido el 2026-12-20 con `diff -r`). Antes el submódulo ocupaba 292 MB de `.git`
  más 209 MB de checkout.
- **Los headers de la UAPI del kernel**: del kernel que fija [midlanx/core-generator](https://github.com/midlanx/core-generator)
  (`ir/linux`, 7.2-rc4, `3dab139d`), con `make headers_install`. Un solo pin del kernel para el IR, `midland-uapi`
  y la libc. Hoy se toman de un árbol local: `MIDLANX_LINUX`, o por defecto `../core-generator/ir/linux`.
  **Pendiente:** que el release de core-generator publique los headers instalados, y que `just kernel-headers` los
  baje de ahí sin clonar el kernel. El kernel sí queda como submódulo en core-generator: el paso `since` recorre la
  historia de git del kernel para saber desde qué versión existe cada ítem, y un tarball no la trae.
- **`libc/rt`** depende sólo de `midland-uapi` (`=0.1.0-rc.2`: las syscalls, las constantes y los tipos de la UAPI del kernel fijado; no_std y sin dependencias propias) y de `core`, con `build-std`. No tiene números de syscall ni constantes de la UAPI a mano; lo del kernel que no está en la UAPI instalada (`NSIG` de x86_64, `TASK_COMM_LEN`, `CPUCLOCK_*`) está en `libc/rt/src/abi.rs`, y `uapi_fuente` lo compara con el fuente del kernel. **Pendiente, bloquea el merge:** rc.2 todavía no está en crates.io. Hasta que lo esté, esta rama no compila en un clon limpio (cargo no resuelve `=0.1.0-rc.2`; el `libc/rt/Cargo.lock` de la rama no lo trae). En cuanto se publique, se regenera `libc/rt/Cargo.lock` con rc.2 y **se commitea en este mismo PR**: `check-no-libc` corre con `--locked` y falla con un lock que no lo tiene. Para probar antes, un `[patch.crates-io]` por ruta a una copia del crate generado con la versión en rc.2, sólo local: ni el `[patch]` ni el lock con la ruta se commitean.
  **Pendiente para core-generator (`exit_group`):** `midland_uapi::raw::exit_group` (y `raw::exit`) terminan en `unreachable_unchecked`; antes de la UAPI la isla caía de `exit_group` a `exit` si volvía, y ahora, si volviera (inferencia, sin medir: un filtro seccomp con `SECCOMP_RET_ERRNO` sobre `exit_group`), sería comportamiento indefinido en vez de un fallo ruidoso (regla 5). La isla no lo puede arreglar sola sin escribir el número de syscall a mano (`nr` es `pub(crate)`). Propuesta: que el generador cierre las syscalls `-> !` con una trampa (`ud2`/abort) en vez de `unreachable_unchecked`, o que exponga el retorno crudo (`exit_group_raw -> isize`) y el número.
- **El toolchain y el target de Rust**: copias (`rust-toolchain.toml`, `targets/x86_64-unknown-linux-midland.json`)
  de las de core-generator (`rust-toolchain.toml`, `uapi/targets/`); `just check-igual-al-generador` falla si son
  distintas.

**Lo que produce**, y lo que usan los demás:
- `build/sysroot`: `crt1.o`, `libc.a`, `libm.a`, los builtins de compiler-rt, libc++, libc++abi, libunwind y los
  headers (los de LLVM libc, los de libc++ y los del kernel);
- `build/libc/libmidland-c.a` (con la isla en Rust de `libc/rt`);
- los **overlays de `libc/include`**: los consumidores los incluyen desde el fuente (`-I<libc>/libc/include`), antes
  que `build/sysroot/include`;
- `check-isla`, el contrato de la isla, en su propio archivo (`isla.just`, importado por el `justfile`) para que viaje
  en el SDK: `just --justfile <isla.just> check-isla <binario>`.

**Lo usan:** [midlanx/core](https://github.com/midlanx/core) (las pruebas que se enlazan con C), el runtime de
Swift, y en GitLab todavía `frameworks/ui`, `frameworks/video`, `frameworks/audio`, `platform/compositor`,
`platform/devtools` y las apps, por la ruta del árbol viejo (`~/midland2/core/libc`).

## El SDK: lo que se publica

**`just sdk`** arma `build/sdk/midlanx-sdk-<VERSION>-x86_64-linux.tar.zst` (3,7 MB) y su `SHA256SUMS`. Es lo que un
proyecto usa para compilar contra la libc de Midland sin clonar este repo ni compilar LLVM. **Sólo Meson** (William,
2026-12-20: "cmake esta prohibido en midland. si un tercero lo usa mal por el nosotros solo meson"): un cross file,
nada de toolchain files de CMake. CMake se usa sólo adentro, porque LLVM no compila con otra cosa.

```
midlanx-sdk-<v>-x86_64-linux/
  sysroot/include, sysroot/lib   LLVM libc, libc++, libunwind, builtins, headers del kernel, libmidland-c.a
  overlays/                      los headers de libc/include (van antes que sysroot/include)
  share/meson/midlanx-x86_64.ini el cross file, con rutas relativas a sí mismo (@DIRNAME@)
  share/just/isla.just           check-isla
  licenses/                      LLVM, los headers del kernel (con la Linux-syscall-note) y Midland
  README.md
```

```bash
meson setup build --cross-file <sdk>/share/meson/midlanx-x86_64.ini
just --justfile <sdk>/share/just/isla.just check-isla build/<binario>
```

- **El compilador está fijado por la versión mayor**: el cross file pide `clang-23`, `clang++-23`, `llvm-ar-23` y
  `llvm-strip-23` (los binarios con la versión en el nombre, como los instalan Fedora y apt.llvm.org); si no están,
  Meson falla. Con ese mismo LLVM se compila todo acá (`llvm_cc` en el `justfile`). Un SDK sin el compilador fijado
  dejaría el resultado a merced del clang de cada máquina (regla 3).
- **El cross file usa `-nostdlibinc`**, no `-nostdinc` con `-idirafter` al directorio de recursos de clang: así no
  lleva rutas del clang de quien lo arma, y los headers propios de clang (`stddef.h`…) siguen entrando.
- **El orden de enlace del cross file es el contrato de la isla**: `libmidland-c.a` antes que libc++/libc++abi y que
  `libc.a`. `-static -nostdlib`: sólo ejecutables estáticos (`shared_library()` no sirve).
- **`libmidland-c.a` se rehace como archive normal**: Meson la arma como thin archive (con rutas a `build/libc`), que
  copiado no enlaza. La receta falla si algún `.a` del SDK no empieza con `!<arch>`.
- **Sin rutas del build adentro**: LLVM libc y libc++ se compilan con `-ffile-prefix-map=<clon>=/midlanx-libc`
  (sin eso, `libc.a` y libc++ llevaban la ruta del clon, con el home de quien compila, por `__FILE__` y la
  información de depuración). `just sdk` falla si algún archivo del SDK lleva la ruta del build.
- **Reproducible, bit a bit**: el orden, los dueños y las fechas del tarball salen del commit
  (`SOURCE_DATE_EPOCH`). Medido el 2026-12-20: el mismo commit compilado desde cero en dos directorios distintos da
  el mismo sha256 del tarball.

Medido el 2026-12-20: un proyecto Meson nuevo, con el SDK extraído en otro directorio, compila un programa en C
(hilos, `getenv`, stdio, `<linux/futex.h>`) y otro en C++ (`std::thread`, excepciones, `thread_local`,
`std::format`); los dos corren, salen estáticos (sin `PT_INTERP` ni `NEEDED`) y pasan `check-isla`.

**Pendiente:** el CD que lo compila con el LLVM 23 de apt.llvm.org y lo publica en el GitHub Release `vX.Y.Z`, y que
los consumidores (empezando por midlanx/core) lo bajen con la versión y el hash fijados.

## Comandos

Todo comando vive en el `justfile`; no hay scripts sueltos. `just` lista las recetas.

```bash
# desde cero (o `just setup`, que hace los cinco)
just llvm-fetch       # el tarball de LLVM a build/dl, con el sha256 y la firma GPG verificados
just kernel-headers   # los headers de la UAPI del kernel de core-generator → build/sysroot/include
just llvm-libc        # LLVM libc + Scudo + builtins (con los parches) → build/sysroot
just libcxx           # libc++ sobre esa libc (sólo usa los headers de libc/, no la compila)
just libc             # nuestra parte C23 y libc/rt + sus tests → build/libc/libmidland-c.a

# pruebas
just check-isla <binario>  # que las funciones de pthread_t de un binario sean las de la isla y no las de LLVM
just suite                 # libc, sus datos por hilo y check (build/suite.txt)
just check                 # reglas duras y toolchain igual al de core-generator

# el SDK
just sdk                   # build/sdk/midlanx-sdk-<VERSION>-x86_64-linux.tar.zst y SHA256SUMS

# PoC contra un build de Mesa (su build/, sólo lectura): vk_render re-enlazado con esta libc
just vk-render-core <build>   # y stdio-mesa-poc: ¿radv pierde datos del stdio al salir?
```

**Un test solo:** `meson test -C build/libc <nombre>` (p. ej. `mutex`, `dirent`, `cxx`). La lista de
tests está en `libc/meson.build` y en `libc/src/<área>/meson.build`.

**Después de tocar `libc/`:** además de `just libc`, re-enlazar radv (`just vk-render-core`) y comparar el PNG. La
suite de la libc no recompila Mesa, y una vez un header de la libc rompió radv sin que nadie lo viera.

Paquetes del host para compilar: clang, lld y llvm **23** con la versión en el nombre (`clang-23`, `llvm-ar-23`,
`llvm-nm-23`…), `cmake` (sólo para LLVM), `meson`, `ninja`, `make`, `curl`, `gpg`, `xz` y `zstd`; Rust con rustup. El host compila; el resultado no usa nada del host.

## Reglas duras

1. **Sin glibc.** No es "sin libc": Mesa, libc++ y el runtime de Swift necesitan una, y la traemos
   nosotros. Base: LLVM libc; lo que falta, en C23 propio (`libc/`). No musl, no Alpine.
   [ADR 0002](docs/adr/0002-la-libc-de-midland-ui.md).
2. **Nada de GNU en la pila de runtime.** C++ es libc++/libc++abi/libunwind de LLVM, nunca libstdc++
   ni libgcc_s. Se enlaza con `lld`, nunca con `ld.bfd`.
3. **De la máquina, sólo el kernel.** Ninguna librería ni archivo de datos de la distro. Todo lo
   ajeno (kernel, LLVM, Mesa) se compila desde el fuente, fijado a un commit.
4. **Pasarle los problemas al kernel.** Sincronización sobre `futex`, eventos con `eventfd`,
   memoria con `memfd`; no capas propias que reimplementen lo que el kernel ya resuelve.
5. **Fallar ruidoso.** Nada de stubs que reporten éxito sin hacer nada (el `dladdr` de LLVM libc
   hacía eso). Un test que no puede correr en el entorno sale con 77 (SKIP), nunca como OK.
6. **No rehacer lo que existe.** LLVM libc, Mesa y libc++ se usan; se reemplazan piezas de a una y
   sólo con una suite de tests que lo cubra.
7. **Lenguajes:** Rust, C23 y C++23/26 donde ayude. Swift para la UI.
8. **El piso primero.** Medido, testeado, con pruebas contra el kernel real.

**Reglas de William de esta fase** ([RFC 0001](https://gitlab.com/midland2/platform/docs/-/blob/feat/poc/docs/rfc/0001-la-arquitectura-de-midland-ui.md) §1, §3 y §10, en platform/docs, todavía en GitLab; las citas están ahí):

- **RFC antes de ADR.** Toda pregunta de arquitectura se escribe primero en un RFC (`docs/rfc/`), con
  opciones, pros, contras y lo medido. Un ADR sólo registra lo que William decidió en el RFC, con su
  cita. Lo que no está en el RFC 0001 §3 no está decidido, aunque un doc lo dé por hecho.
- **Midland cumple la UAPI del kernel, no POSIX.** El código de Midland (Rust) habla con el kernel por
  `midland-uapi` y `midlanx-core`, con las primitivas modernas (`futex_waitv`, `rseq`, `io_uring`,
  `pidfd`, `clone3`, `memfd` sellado…). La libc es una isla para Mesa, libc++ y el runtime de Swift, y
  se usa lo mínimo posible.
- **midland-libc parchea LLVM libc cuando es la mejor ingeniería** (William, 2026-12-01: "USAMOS MIDLAND-libc que
  es el mecanismo que ya tenemos.!!!!!! para parchar la libc!!!!! usando la mejor solucion de ingenieria"; "parchar..
  o hacer un PR no es de ingenieria.!!! es de burocracia opensource"). Lo que falla se arregla con una pieza propia
  (sobre `midlanx-core` o en C23) o con un parche numerado en `libc/patches/llvm/`, que `just llvm-libc` aplica
  sobre la copia extraída del tarball fijado (`build/llvm-src`). Cada parche entra con una prueba que falla sin él. No se
  manda nada a LLVM.
- **Los criterios son hipótesis de exploración, no leyes.** Cada PoC prueba las opciones y también los
  criterios; si uno cuesta demasiado, se dice con el número.
- **El foco es el framework.** Nadie toma decisiones del userspace fuera del framework (procesos
  aparte, aislamiento, varias apps) mientras dure esta fase.


## Cómo está organizada la libc (`libc/`)

- `src/<área>/` con su propio `meson.build`, que agrega a `sources` y a `c_tests`. Áreas: raíz
  (threads, directorios, dl, stdio extra, syslog, pwd), `proc/` (entorno, sysconf, tiempo, archivos
  temporales), `kernel/` (eventfd, inotify, flock, memfd, señales).
- `include/` son **overlays**: cada header hace `#include_next` del de LLVM libc (con el
  `#pragma clang diagnostic` alrededor) y agrega lo que falta. Se copia el patrón de
  `libc/include/link.h`. Si LLVM no tiene el header, uno nuevo con `#pragma once`.
- **Nada de la UAPI se copia a mano** (William, 2026-12-21: "reusar lo que ya tiene la uapi en la libc, y no que la
  libc sea una duplicacion de la uapi + posix"). Un overlay que necesita una constante del kernel incluye el header
  UAPI (`<linux/fcntl.h>`, `<linux/limits.h>`, `<asm/socket.h>`, `<linux/timerfd.h>`…): conviven con los de LLVM libc
  (`libc/tests/uapi_includes.{c,cpp}` lo mide en C23 y C++23). Si el header del kernel choca con el de LLVM libc
  (`elf.h`, `time.h`, `sys/resource.h`, `asm/signal.h`), la copia queda con un comentario del porqué y
  `libc/tests/uapi_copias.c` la compara con el header del kernel en un TU aparte. Si no existe header UAPI
  (`MNT_*`, `MSG_*`, `DT_*`, el tamaño del sigset, `MAX_ERRNO`, `CPUCLOCK_*`, y las constantes de `libc/rt/src/abi.rs`),
  `libc/tests/uapi_fuente.c` la compara con el fuente del kernel (`just libc` pasa `MIDLANX_LINUX`). Sin árbol sale con
  77 (SKIP): `just libc` termina entonces con 77 después de correr todo, y `just suite` lo muestra como SKIP, no OK.
- Syscalls por `src/internal/syscall_ret.h`: `midland_syscall()` devuelve -1 y pone `errno`;
  `midland_syscall6()` devuelve el `-errno` crudo, que es lo que necesitan las `pthread_*` (devuelven
  el código de error y no tocan `errno`).
- Reemplazar una función de LLVM libc que está mal es definirla: `libmidland-c.a` se enlaza antes
  que `libc.a` y gana. Así se reemplazaron `getenv`, `sysconf`, `dladdr`, los mutex y los directorios.

**Antes de escribir una función, ver si LLVM libc ya la tiene:**
`nm build/sysroot/lib/libc.a | grep ' T nombre$'` y
`build/llvm-src/libc/config/linux/x86_64/entrypoints.txt`. Si existe y sólo falta la declaración, va
sólo la declaración en el overlay. Que esté en la lista no garantiza que funcione: ver abajo.

## LLVM libc 22.1.8: no confiar a ciegas

Tiene fallas silenciosas: compilan, enlazan y fallan en ejecución. Las conocidas:

- `dladdr`, `dlopen`, `dlsym` son stubs. `dladdr` devolvía "éxito" sin llenar nada; ya está
  reemplazada.
- `thrd_success` vale 4, no 0. Todo código que compare resultados de C11 con 0 está mal.
- `getenv` leía una copia de arranque (reemplazada); `sysconf` devolvía 0 para casi todo
  (reemplazada).
- `fopen` rechaza el modo `"e"` con `EINVAL`. Usar `open(O_CLOEXEC)` + `fdopen`.
- `pthread_t` es un struct, no un número. libc++ usa `libc/include/__external_threading`.
- `timerisset` tiene un `;` de más.
- El stdio: el lock del `FILE` no era recursivo, `exit` no vaciaba los streams y `fflush(NULL)` daba SIGSEGV.
  Arreglado con `libc/patches/llvm/0001`–`0004` (anexo C.15 del RFC 0001).

La tabla completa, con qué se hizo con cada una, está en el doc 10.

## Trampas

- **Meson:**
  - Deduplica `-isystem` repetidos: usar la forma unida (`-isystem/ruta`).
  - El `-I.` implícito del directorio de build hace que `#include <mutex>` encuentre el ejecutable
    de test `mutex`: los tests usan `implicit_include_directories: false`.
- **El orden de enlace** (contrato v2.3 Q5): `libmidland-c.a`, con la isla, va **antes** que `libc++.a` y
  `libc++abi.a` (`__cxa_thread_atexit` está en los dos) y que `libc.a` (la isla reemplaza a LLVM). Si no, lld
  da "duplicate symbol" o toma el de libc++abi. `just check-isla` lo verifica en un binario.
- **Rust:** toolchain fijado en `rust-toolchain.toml` (1.98.1 con `rust-src`); el target propio necesita
  `RUSTC_BOOTSTRAP=1` (las recetas lo ponen). `libc/rt` tiene su workspace propio: `build-std` sólo de `core` y
  TLS local-exec.

## Docs

- `docs/09-radv-sin-glibc-medicion.md`: qué le pide radv a la libc, y cuánto cubre LLVM libc.
- `docs/10-radv-sobre-la-libc-de-midland-ui.md`: lo hecho, la pila completa y la tabla de las fallas de LLVM libc.
- `docs/18-el-arranque-sin-circulo.md`: cómo arranca Midland sin un círculo entre el kernel, la libc y el
  toolchain.
- Los docs 15 (qué le pide el runtime de Swift a la libc) y 17 (los hilos, la isla y el ejecutor) están en
  el repo de Swift (todavía en GitLab, `langs/swift`).
- `docs/adr/0002-la-libc-de-midland-ui.md`: la decisión de la libc.
- Lo de todo Midland (la historia, RFC 0001 y sus anexos, como el C.15 del stdio y el B de Swift, RFC 0007, ADR
  0001) está en [platform/docs](https://gitlab.com/midland2/platform/docs).

## Hacia dónde va (William, 2026-12-02; dirección, sin diseño cerrado)

- **libc como un backend del IR de [midlanx/core-generator](https://github.com/midlanx/core-generator).** Lo que la libc
  necesita del kernel (syscalls, constantes, structs) saldría del mismo IR del que sale `midland-uapi`, con el `desde`
  (disponibilidad por versión del kernel), en vez de instalar los headers del kernel enteros.
  Abierto: si ese backend es C23, Rust expuesto por FFI, o los dos como hoy (`libc/src` en C23 y `libc/rt` en Rust);
  FFI le quita a C23 cosas propias (macros, inline, tipos exactos de los headers).
- **Abierto, a medir antes de decidir:** el sysroot instala hoy los headers de la UAPI completos, y Mesa, libc++ y
  Swift incluyen `<linux/…>` y `<asm/…>` directamente. Un backend que emite sólo lo que piden los manifiestos tiene
  que cubrir lo que esas bibliotecas incluyen, o el sysroot sigue necesitando esos headers de otro lado.
- **El runtime: un núcleo y dos contratos** (William, 2026-12-02; pre-RFC). Las funcionalidades del runtime (arranque,
  TLS, hilos, locks sobre `futex`, el malloc, el fin de hilo y de proceso, las fallas) se escriben una vez en Rust,
  sobre el kernel, en el núcleo del runtime (hoy el módulo `rt` de `midlanx-core`). Encima, dos fachadas: la de Midland (Rust) y la de POSIX (esta libc).
  - La libc depende del runtime, nunca al revés. `libc/rt` deja de tener su `sys.rs` (syscalls con números a mano)
    y sus propios locks: se apoya en el núcleo y en `midland-uapi`.
  - Los dos heaps (RFC 0004 §0) son **un solo allocator con dos instancias**: el `malloc` de esta libc es la
    instancia de la isla del malloc de Midland (hoy `midlanx_core::alloc`). Mientras no exista, la isla sigue con
    Scudo. El prototipo viejo del allocator de la isla (`libc/rt/src/alloc`, apagado, sólo para medir contra Scudo)
    se borró el 2026-12-20 (William: "si borra ese malloc por que ya lo tenemos en el core"); lo medido con él está
    en los docs 30 y 31 de GitLab (`core/alloc`).
  - La fachada POSIX va en Rust donde es traducción fina sobre el núcleo (`pthread_*`, `malloc`/`free`, `exit`) y en
    C23 donde el contrato exige C: headers, macros, `static inline`, funciones variádicas (`printf`, `open`, `ioctl`:
    Rust estable no las puede definir) y `setjmp`/`longjmp`.
- **La semántica de POSIX no se filtra al núcleo** (William, 2026-12-02). POSIX trae obligaciones que el contrato de
  Midland no quiere: un `pthread_t` para cualquier hilo (incluso los que no creó), los destructores de datos por hilo
  repetidos hasta 4 veces, `fork` con locks tomados, `errno` por hilo, la cancelación y las señales asíncronas. El
  núcleo tiene que **permitir** todo eso sin **imponérselo** a Midland (por ejemplo, el gancho de fin de hilo existe para
  que la fachada POSIX corra sus destructores; un hilo de Midland no paga por ellos). **Si algo, por alguna razón, tiene
  que imponerse sí o sí, va detrás de una feature, para apagarlo y no usarlo en Midland.**
- **Publica paquetes:** lo compilado (el sysroot con LLVM libc, libc++ y libmidland-c) va a un GitHub Release desde
  el CD. Los consumidores bajan la versión fijada, con su hash, sin clonar este repo ni bajar LLVM.

- **Cómo se rompe el círculo kernel–libc–toolchain** (etapa 0 en otra máquina, después self-hosting): doc 18,
  `docs/18-el-arranque-sin-circulo.md`.

## Cómo se trabaja el repo: GitHub Flow

El repo vive en [github.com/midlanx/libc](https://github.com/midlanx/libc), con GitHub Flow como el resto de midlanx:
`main` protegida, todo entra por PR, una rama por cambio (`tipo/descripcion`), Conventional Commits (tipo en inglés,
descripción y cuerpo en español, con el porqué). **Los PR los une William**, nunca un agente. La versión tiene una
sola fuente: `VERSION`.

**Pendiente:** el CI (formato y lint de C23 y Rust, `just check` y la suite de la libc, con la caché de LLVM por el
hash de la versión y los parches, como `hashFiles()` en core-generator) y el CD que compila y publica el sysroot.

## Convenciones

- Docs y commits en español, con el porqué; código e identificadores en inglés.
- Toda pregunta de arquitectura va primero a un RFC; el ADR sólo registra lo que William decidió ahí, con su
  cita. Los RFC de todo Midland viven en [platform/docs](https://gitlab.com/midland2/platform/docs) (todavía en
  GitLab).
- Los docs distinguen lo **medido** (con fuente o comando) de la **inferencia** (marcada como tal).
- Nada entra sin test. Los tests corren contra el kernel real, no contra mocks.
- Lo de afuera se fija por versión y hash (LLVM, el kernel); moverlo invalida lo medido hasta re-medir.
- Nunca `git commit -a` ni `git add -A`: rutas explícitas. Nunca `push --force`.
