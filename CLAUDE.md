# midland2/core/libc

**midland-libc**, la libc de la isla: la que necesitan Mesa, libc++ y el runtime de Swift, que el código de
Midland en Rust no usa (habla con el kernel por `midland-uapi` y `midland-kernel`). Es:
- **LLVM libc 22.1.8** en full build, con **Scudo** como malloc (el heap de la isla), desde el submódulo
  `llvm-project` fijado y con los parches numerados de `libc/patches/llvm/`, que se aplican sobre una copia del
  fuente (`build/llvm-libc-src`);
- **libmidland-c** (`libc/`): lo que a LLVM libc le falta o hace mal, en C23 (`libc/src`, `libc/include`) y en
  Rust (`libc/rt`: los datos por hilo, `exit` y la salida de `print`);
- **libc++, libc++abi y libunwind** de LLVM sobre ella, y los builtins de compiler-rt.

**Swift vive en [core/swift](https://gitlab.com/midland2/core/swift)** desde el 2026-12-02 (William: "necesitamos
core/swift … es terminar midland-swift"): el runtime 6.3.3 con sus parches, el puente Swift–Rust, el ejecutor de
Swift Concurrency sobre hilos de Midland (`midland-swift-exec`), sus pruebas y los docs 15 y 17. Se compila allá,
contra lo compilado de acá.

**De paso, hasta que el árbol se mude:** el workspace de Cargo de la raíz (`Cargo.toml`, `Cargo.lock`) con
`swift-exec/`, `tests/rust/swift_bridge` y `tests/rust/swift_ffi` siguen acá, sin recetas, sólo porque el `[patch]`
de `~/midland2/.cargo/config.toml` apunta `midland-swift-exec` a `core/libc/swift-exec`: si esa carpeta o su
workspace faltan, Cargo no carga ningún workspace del árbol (medido el 2026-12-02: `just libc` falla con "failed to
load source for dependency `midland-swift-exec`"). Se borran cuando el `[patch]` apunte a `core/swift/swift-exec`.
Las copias que valen son las de core/swift.

**Hoy todo se enlaza estático porque LLVM libc no soporta linking dinámico.** Es una limitación de LLVM libc, no
una decisión de diseño de Midland: si Midland va a tener librerías del sistema dinámicas (como los frameworks de
macOS, que se actualizan con el sistema y no con cada app) está sin decidir. No asumir que Midland es todo estático.

## De quién depende y quién depende de él

- **Depende de** `core/uapi`: los headers de la UAPI del sysroot salen de su kernel fijado (el submódulo
  `linux`), por la ruta del árbol (`~/midland2/core/uapi/linux`), y `libc/rt` trae `midland-uapi` por git.
- **Lo usan, compilado y por la ruta del árbol** (`~/midland2/core/libc/build/sysroot` y
  `build/libc/libmidland-c.a`): las pruebas que se enlazan con C de `core/kernel`, `core/alloc` y `core/rt`, el
  la comparación con clang de `core/uapi`, `core/swift` (el runtime de Swift se compila contra esta libc),
  `frameworks/ui`, `frameworks/video`, `platform/compositor` y `apps/reloj`. `check-isla` (el contrato de la isla)
  también es de acá: lo llaman core/swift, los frameworks y las apps con `just --justfile <core/libc>/justfile`.

## El árbol ~/midland2 y cómo se usan los repos entre sí

Core se partió el 2026-12-01 en cinco repos (RFC 0007 §4 J; William: "hagalo ahora"), con la historia de sus
archivos: `core/uapi`, `core/kernel`, `core/alloc`, `core/rt` y `core/libc`. Los docs de todo Midland (RFC 0001
y sus anexos, RFC 0007, ADR 0001) están en [platform/docs](https://gitlab.com/midland2/platform/docs).

**El árbol local** es `~/midland2`, con las mismas rutas que el grupo `midland2` de GitLab. Cada repo es un
clon normal en `feat/poc`, no un worktree:

```
~/midland2/core/{uapi,kernel,alloc,rt,libc,swift}
~/midland2/frameworks/{ui,video,audio}
~/midland2/platform/{compositor,devtools,docs}
~/midland2/apps/{reloj,calculadora}   ~/midland2/apps/mousike/macos
~/midland2/.cargo/config.toml          el [patch] local de todo el árbol
```

Para armarlo: `git clone -b feat/poc https://gitlab.com/midland2/<ruta>.git ~/midland2/<ruta>` por repo. El
`.cargo/config.toml` del árbol se copia del CLAUDE.md de `frameworks/ui`.

**Las dependencias son de Rust, por Cargo, y nunca por submódulo:**
- El grafo es `uapi ← kernel ← alloc ← rt` (RFC 0007 §2).
- Se declaran por git, con
  `midland-kernel = { git = "https://gitlab.com/midland2/core/kernel.git", branch = "feat/poc" }`. Cuando haya
  versiones, por tag.
- **En el árbol, Cargo usa la carpeta.** `~/midland2/.cargo/config.toml` tiene un
  `[patch."https://gitlab.com/midland2/…"]` por repo, que apunta a `~/midland2/<ruta>`. Cargo busca la config
  subiendo desde el directorio donde corre, así que vale para todo el árbol. Editar core y verlo en un
  consumidor no pide ningún commit.
- **El `Cargo.lock` que se commitea es el de GitLab.** Mientras el `[patch]` está puesto, Cargo le borra las
  líneas `source` de los crates parchados. No se commitea así: `just lock` lo regenera desde `/`, fuera del
  árbol, y lo verifica con `--locked`.
- Cada repo patchea en su raíz su propia URL a `.`. Así, si una prueba trae `midland-rt` por git, sigue usando
  el `midland-kernel` de este clon y no hay dos copias.

**Lo compilado** se toma por la ruta del árbol, sin copias:
- de `core/libc` (el sysroot con LLVM libc, libc++ y los headers del kernel; `libmidland-c`), en
  `~/midland2/core/libc/build/`;
- de `core/swift` (el runtime de Swift), en `~/midland2/core/swift/build/` (hasta que los consumidores se
  muden, todavía leen el build viejo de `~/midland2/core/libc/build/swift-runtime`);
- de `frameworks/video` (radv).

Publicarlo en el Package Registry de GitLab desde las ramas protegidas, por CI, es la fase siguiente
(pendiente).

**El toolchain y el target** son copias en cada repo: `rust-toolchain.toml` y
`targets/x86_64-unknown-linux-midland.json`. La fuente es `core/uapi` (`generator/targets/`).
`just check-igual-al-arbol`, que corre dentro de `just check`, falla si la copia de este repo es distinta.

**Los submódulos que quedan** son externos y sólo los tiene el repo que los usa: `linux` en `core/uapi`,
`llvm-project` en `core/libc` y `mesa` en `frameworks/video`. Llevan `update = none`, para que Cargo y
SwiftPM no los bajen en cada consumidor. Las recetas que los necesitan los bajan con `--checkout`.

## Comandos

Todo comando vive en el `justfile`; no hay scripts sueltos. `just` lista las recetas. Rust y los paquetes del
sistema se instalan con `just deps` y `just rust-install` de `core/uapi`.

```bash
# primera vez: el kernel fijado en core/uapi (just kernel allá) y LLVM acá
just llvm-libc-fetch  # LLVM sparse: sólo libc, runtimes y lo que piden

# build, en este orden (o `just setup` para los cuatro primeros pasos)
just llvm-libc        # LLVM libc + Scudo + builtins + UAPI del kernel → build/sysroot
just libcxx           # libc++ sobre esa libc (sólo usa los headers de libc/, no la compila)
just libc             # nuestra parte C23 y libc/rt + sus tests → build/libc/libmidland-c.a
# Swift, en core/swift: just swift-toolchain · swift-runtime · swift-exec-test

# pruebas
just check-isla <binario>  # que las funciones de pthread_t de un binario sean las de la isla y no las de LLVM
just suite               # libc, sus datos por hilo y check (build/suite.txt)
just check               # reglas duras y toolchain igual al de core/uapi
just lock                # regenera Cargo.lock (de paso, ver arriba) y libc/rt/Cargo.lock contra GitLab

# PoC contra un build de frameworks/video (su build/, sólo lectura): vk_render re-enlazado con esta libc
just vk-render-core <build de video>   # y stdio-mesa-poc: ¿radv pierde datos del stdio al salir?
```

**Un test solo:** `meson test -C build/libc <nombre>` (p. ej. `mutex`, `dirent`, `cxx`). La lista de
tests está en `libc/meson.build` y en `libc/src/<área>/meson.build`.

**Después de tocar `libc/`:** además de `just libc`, re-enlazar radv (`just vk-render-core`, o `radv-test
vk_render` en `frameworks/video`) y comparar el PNG. La suite de la libc no recompila Mesa, y una vez un header
de la libc rompió radv sin que nadie lo viera.

Paquetes del host para compilar: `clang`, `lld`, `llvm` (llvm-ar), `cmake`, `meson`, `ninja`. El host compila;
el resultado no usa nada del host.

## Reglas duras

1. **Sin glibc.** No es "sin libc": Mesa, libc++ y el runtime de Swift necesitan una, y la traemos
   nosotros. Base: LLVM libc; lo que falta, en C23 propio (`libc/`). No musl, no Alpine.
   [ADR 0002](https://gitlab.com/midland2/core/libc/-/blob/feat/poc/docs/adr/0002-la-libc-de-midland-ui.md), en core/libc.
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

**Reglas de William de esta fase** ([RFC 0001](https://gitlab.com/midland2/platform/docs/-/blob/feat/poc/docs/rfc/0001-la-arquitectura-de-midland-ui.md) §1, §3 y §10, en platform/docs; las citas están ahí):

- **RFC antes de ADR.** Toda pregunta de arquitectura se escribe primero en un RFC (`docs/rfc/`), con
  opciones, pros, contras y lo medido. Un ADR sólo registra lo que William decidió en el RFC, con su
  cita. Lo que no está en el RFC 0001 §3 no está decidido, aunque un doc lo dé por hecho.
- **Midland cumple la UAPI del kernel, no POSIX.** El código de Midland (Rust) habla con el kernel por
  `midland-uapi` y `midland-kernel`, con las primitivas modernas (`futex_waitv`, `rseq`, `io_uring`,
  `pidfd`, `clone3`, `memfd` sellado…). La libc es una isla para Mesa, libc++ y el runtime de Swift, y
  se usa lo mínimo posible.
- **midland-libc parchea LLVM libc cuando es la mejor ingeniería** (William, 2026-12-01: "USAMOS MIDLAND-libc que
  es el mecanismo que ya tenemos.!!!!!! para parchar la libc!!!!! usando la mejor solucion de ingenieria"; "parchar..
  o hacer un PR no es de ingenieria.!!! es de burocracia opensource"). Lo que falla se arregla con una pieza propia
  (sobre `midland-kernel` o en C23) o con un parche numerado en `libc/patches/llvm/`, que `just llvm-libc` aplica
  sobre una copia del fuente fijado (`build/llvm-libc-src`). Cada parche entra con una prueba que falla sin él. No se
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
- Syscalls por `src/internal/syscall_ret.h`: `midland_syscall()` devuelve -1 y pone `errno`;
  `midland_syscall6()` devuelve el `-errno` crudo, que es lo que necesitan las `pthread_*` (devuelven
  el código de error y no tocan `errno`).
- Reemplazar una función de LLVM libc que está mal es definirla: `libmidland-c.a` se enlaza antes
  que `libc.a` y gana. Así se reemplazaron `getenv`, `sysconf`, `dladdr`, los mutex y los directorios.

**Antes de escribir una función, ver si LLVM libc ya la tiene:**
`nm build/sysroot/lib/libc.a | grep ' T nombre$'` y
`llvm-project/libc/config/linux/x86_64/entrypoints.txt`. Si existe y sólo falta la declaración, va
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
- **El `Cargo.lock` en el árbol:** cada build con el `[patch]` de `~/midland2/.cargo/config.toml` reescribe
  `Cargo.lock` y `libc/rt/Cargo.lock` (`[[patch.unused]]`, sin `source`); `just libc` compila `libc/rt` con
  cargo. No se commitean así: `git checkout --` y, si cambió una dependencia, `just lock`.
- **Rust:** toolchain fijado en `rust-toolchain.toml` (1.98.1 con `rust-src`); el target propio necesita
  `RUSTC_BOOTSTRAP=1` (las recetas lo ponen). `libc/rt` tiene su workspace propio: `build-std` sólo de `core` y
  TLS local-exec.

## Docs

- `docs/09-radv-sin-glibc-medicion.md`: qué le pide radv a la libc, y cuánto cubre LLVM libc.
- `docs/10-radv-sobre-la-libc-de-midland-ui.md`: lo hecho, la pila completa y la tabla de las fallas de LLVM libc.
- `docs/18-el-arranque-sin-circulo.md`: cómo arranca Midland sin un círculo entre el kernel, la libc y el
  toolchain.
- Los docs 15 (qué le pide el runtime de Swift a la libc) y 17 (los hilos, la isla y el ejecutor) están en
  [core/swift](https://gitlab.com/midland2/core/swift).
- `docs/adr/0002-la-libc-de-midland-ui.md`: la decisión de la libc.
- Lo de todo Midland (la historia, RFC 0001 y sus anexos, como el C.15 del stdio y el B de Swift, RFC 0007, ADR
  0001) está en [platform/docs](https://gitlab.com/midland2/platform/docs).

## Hacia dónde va (William, 2026-12-02; dirección, sin diseño cerrado)

- **libc como un backend del IR de [core/generator](https://gitlab.com/midland2/core/generator).** Lo que la libc
  necesita del kernel (syscalls, constantes, structs) saldría del mismo IR que usa `core/uapi`, con el @available
  (disponibilidad por versión del kernel), en vez de leerlo del submódulo `linux` de uapi por la ruta del árbol.
  Abierto: si ese backend es C23, Rust expuesto por FFI, o los dos como hoy (`libc/src` en C23 y `libc/rt` en Rust);
  FFI le quita a C23 cosas propias (macros, inline, tipos exactos de los headers).
- **Abierto, a medir antes de decidir:** el sysroot instala hoy los headers de la UAPI completos, y Mesa, libc++ y
  Swift incluyen `<linux/…>` y `<asm/…>` directamente. Un backend que emite sólo lo que piden los manifiestos tiene
  que cubrir lo que esas bibliotecas incluyen, o el sysroot sigue necesitando esos headers de otro lado.
- **El runtime: un núcleo y dos contratos** (William, 2026-12-02; pre-RFC). Las funcionalidades del runtime (arranque,
  TLS, hilos, locks sobre `futex`, el malloc, el fin de hilo y de proceso, las fallas) se escriben una vez en Rust,
  sobre el kernel, en el núcleo de `core/rt`. Encima, dos fachadas: la de Midland (Rust) y la de POSIX (esta libc).
  - La libc depende del runtime, nunca al revés. `libc/rt` deja de tener su `sys.rs` (syscalls con números a mano)
    y sus propios locks: se apoya en el núcleo y en `midland-uapi`.
  - Los dos heaps (RFC 0004 §0) son **un solo allocator con dos instancias**: el `malloc` de esta libc es la
    instancia de la isla de `midland-alloc`. Cuando exista, el prototipo `libc/rt/src/alloc` (apagado, sólo para
    medir) sobra; borrarlo lo decide William.
  - La fachada POSIX va en Rust donde es traducción fina sobre el núcleo (`pthread_*`, `malloc`/`free`, `exit`) y en
    C23 donde el contrato exige C: headers, macros, `static inline`, funciones variádicas (`printf`, `open`, `ioctl`:
    Rust estable no las puede definir) y `setjmp`/`longjmp`.
- **La semántica de POSIX no se filtra al núcleo** (William, 2026-12-02). POSIX trae obligaciones que el contrato de
  Midland no quiere: un `pthread_t` para cualquier hilo (incluso los que no creó), los destructores de datos por hilo
  repetidos hasta 4 veces, `fork` con locks tomados, `errno` por hilo, la cancelación y las señales asíncronas. El
  núcleo tiene que **permitir** todo eso sin **imponérselo** a Midland (por ejemplo, el gancho de fin de hilo existe para
  que la fachada POSIX corra sus destructores; un hilo de Midland no paga por ellos). **Si algo, por alguna razón, tiene
  que imponerse sí o sí, va detrás de una feature, para apagarlo y no usarlo en Midland.**
- **Publica paquetes:** lo compilado (el sysroot con LLVM libc, libc++ y libmidland-c; el runtime de Swift lo publica
  core/swift) va al Package Registry desde el CD. Los consumidores instalan la dependencia en su versión fijada, sin clonar este repo
  ni bajar `llvm-project`. Así los dos repos con submódulos grandes (`core/generator` con `linux`, `core/libc` con
  `llvm-project`) son los únicos que los necesitan.

- **Cómo se rompe el círculo kernel–libc–toolchain** (etapa 0 en otra máquina, después self-hosting): doc 18,
  `docs/18-el-arranque-sin-circulo.md`.

## Cómo se trabaja el repo: GitLab Flow

GitLab Flow, igual que el resto de midland2 ([platform/docs, docs/gitlab-flow.md](https://gitlab.com/midland2/platform/docs/-/blob/feat/poc/docs/gitlab-flow.md)):
`main` protegida (nadie hace push; los Maintainers unen, sin force push), en modo PoC una sola rama `feat/poc` con
un MR a `main`, releases por tag y GitLab Release. La versión tiene una sola fuente: `VERSION`.

**El pipeline** (`.gitlab-ci.yml`), por ahora tentativo: el escaneo de secretos y el aviso de versión en el MR. Los
jobs de la libc y el CD que compila y publica lo compilado vienen después. Corre en el runner de midland2 (en la
máquina de William, podman sin root); los runners compartidos están apagados.

## Convenciones

- Docs y commits en español, con el porqué; código e identificadores en inglés.
- Toda pregunta de arquitectura va primero a un RFC; el ADR sólo registra lo que William decidió ahí, con su
  cita. Los RFC de todo Midland viven en [platform/docs](https://gitlab.com/midland2/platform/docs).
- Los docs distinguen lo **medido** (con fuente o comando) de la **inferencia** (marcada como tal).
- Nada entra sin test. Los tests corren contra el kernel real, no contra mocks.
- Los submódulos se fijan a un commit; mover uno invalida lo medido hasta re-medir.
- Nunca `git commit -a` ni `git add -A`: rutas explícitas. Nunca `push --force`.
