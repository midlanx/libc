# 18. Cómo arranca Midland sin un círculo: el kernel, la libc y el toolchain

La pregunta (William, 2026-12-02): en una máquina nueva que sólo tiene el kernel, nada funciona sin una libc. bash,
make, el compilador y el linker la necesitan, y sin ellos no se puede compilar ni Rust con su `std`. Pero una libc es
un piso encima del kernel, y para hacerla hace falta leer el kernel con un generador. ¿Qué va primero?

**Respuesta corta:** el kernel nunca dependió de la libc; dependen de ella las herramientas que lo construyen. Esas
herramientas corren la primera vez en otra máquina, y después sobre Midland mismo, con una libc cuya capa de kernel
sale del IR.

![Las etapas y la diferencia entre construir y correr](img/18-el-arranque.svg)

## 1. Construir y correr son dos momentos

El círculo aparece al mezclarlos.

- **El kernel corre sin libc.** Se compila *freestanding* (`-ffreestanding -nostdlib`), trae sus propias funciones
  (`memcpy`, `printk`, sus listas, `lib/string.c`) y no le pide nada a nadie una vez que arranca.
- **Lo que necesita una libc son las herramientas que lo construyen:** `make`, `sh`, el compilador, el linker y los
  programas que kbuild compila y corre en la máquina que construye (`fixdep`, `kconfig`). Son programas POSIX:
  usan la libc de la máquina donde corren.

## 2. Un programa puede correr sólo sobre el kernel

Para arrancar, el kernel ejecuta un archivo ELF como PID 1, y no le importa con qué se hizo. Un binario estático que
hace sus syscalls él mismo corre sobre el kernel solo.

- **Medido:** `tests/hello` de [core/uapi](https://gitlab.com/midland2/core/uapi) es un binario `no_std`, sin
  libc, que abre, escribe y cierra fds con la instrucción `syscall`.
- **Un symlink no es de la libc.** Es una syscall (`symlinkat`, la 266 en x86_64); `ln` es un programa que la llama.
  Un instalador en Rust sobre `midland-uapi` la llama directo.
- **Instalar no necesita bash ni glibc:** un instalador es un binario estático que llama a `mount`, `mkdir`,
  `openat`, `write`, `symlinkat` y `execve`.

## 3. Cómo se rompe el ciclo: las etapas

Como en cualquier sistema operativo, la primera vez se construye **en otra máquina que ya existe**, para la máquina
nueva (compilación cruzada).

1. **Etapa 0, una máquina cualquiera que ya funciona** (hoy, Fedora con glibc). Sus herramientas compilan para el
   destino, todo estático: el kernel, midland-libc, init, el instalador y el toolchain de Midland (clang, lld,
   rustc, make, sh). Se necesita **una sola vez**.
2. **La imagen:** el kernel y todo lo anterior, sin nada de la máquina que la armó. La regla de Midland ya lo dice:
   "el host compila; el resultado no usa nada del host".
3. **Etapa 1, arranca la máquina nueva:** kernel → init (estático) → el instalador.
4. **Etapa 2, Midland se compila a sí mismo** (*self-hosting*) con su propio toolchain. El kernel de la versión N+1
   se compila con herramientas que corren sobre el kernel de la versión N. Desde acá no hace falta ninguna máquina
   de otro sistema.

Así se hizo siempre: la primera glibc se compiló en un sistema con otra libc, el primer GCC con otro compilador, y
Linux From Scratch hace exactamente estas etapas.

**Inferencia, sin medir:** los *bootstrappable builds* (GNU Mes, stage0) arrancan desde una semilla binaria de
unos cientos de bytes, revisable a mano. Reducen cuánto hay que confiar en la máquina de la etapa 0, pero no
eliminan la etapa.

## 4. Dónde entra el IR

Lo que la libc necesita del kernel es **información, no el kernel**: los números de las syscalls, la forma de cada
struct, los valores de las constantes y desde qué versión existe cada cosa. El IR que publica
[core/generator](https://gitlab.com/midland2/core/generator) es exactamente eso, en un archivo.

- La capa de la libc que habla con el kernel se genera **en cualquier máquina**, sin el código del kernel ni sus
  herramientas.
- Trae el @available: la libc generada sabe qué puede usar en cada kernel.
- El kernel y la libc dejan de estar atados al construir: comparten un contrato, el IR, publicado una vez por
  versión.

El IR no elimina la etapa 0. La hace mínima: para armar la base no hace falta el kernel, sólo el IR publicado y un
compilador.

**Un ejemplo que ya está en el kernel:** `nolibc` (`tools/include/nolibc`) no es la ausencia de libc. Es una libc
mínima, sólo en headers, que el kernel usa para sus pruebas (core/uapi la usa en la comparación con clang). Es casi
lo que produciría un backend C23 del IR, con una diferencia: nolibc está escrita a mano y la de Midland saldría del
IR, con el @available.

## 5. ¿La libc aporta algo además de envolver syscalls?

Sí, aunque menos de lo que parece.

| Parte | ¿Es kernel? | En Midland |
|---|---|---|
| Envoltorios de syscalls, constantes, structs, errno | sí: es el IR | generable desde el IR |
| Arranque (`_start`, la pila, TLS), hilos sobre `clone3` y `futex` | casi | `midland-rt`, `midland-kernel` |
| malloc (sobre `mmap`) | lógica propia | el malloc de Midland y Scudo |
| Matemática (`libm`: `sin`, `exp`, `Float80`) | nada de kernel | LLVM libc y la msun de FreeBSD |
| Formato e I/O con buffer (`printf`, stdio), strings | nada de kernel | LLVM libc |
| Locale, zonas horarias, DNS y NSS, cargador dinámico | lógica y archivos de datos | no se usan (todo estático) |

La primera fila es la que no debería aportar nada distinto del kernel, y es la que se genera desde el IR. Las otras
son lógica que hay que tener: para eso está "no rehacer lo que existe" (LLVM libc, Scudo, msun).

## 6. Qué implica para Midland como sistema operativo

1. **El código propio de Midland** (Rust sobre `midland-uapi`) nunca necesita libc: corre en la máquina nueva desde
   el primer segundo (init, el instalador, el compositor).
2. **La libc existe para lo ajeno.** `make`, `sh`, clang, lld y rustc son programas POSIX. Para que Midland se
   compile a sí mismo (etapa 2), tienen que correr sobre midland-libc. Ése es el papel de este repo: la capa de
   kernel generada desde el IR, más la lógica de LLVM libc.
3. **El orden de los paquetes:**
   1. `core/generator` publica el IR;
   2. `core/libc` genera su capa de kernel desde el IR y publica el sysroot;
   3. con ese sysroot se compila el toolchain de Midland, que es un paquete más;
   4. con ese toolchain se compila todo lo demás, incluido el kernel.
