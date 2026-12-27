# midlanx/libc

`midlanx-libc`, la libc de la isla para Mesa, libc++ y el runtime de Swift: LLVM libc 22.1.8, más lo que le falta
en C23 y en Rust (`libc/`), y libc++ sobre ella. Los hilos y el malloc son los de `midlanx-core`, los mismos del Rust de
Midland. Estática, sin glibc y sin nada de la distro. El código de Midland en Rust no la usa: habla con el kernel por [`midland-uapi`](https://crates.io/crates/midland-uapi) y
[`midlanx-core`](https://github.com/midlanx/core).

Sin submódulos: LLVM sale del tarball de su release, con el sha256 fijado y la firma GPG verificada, y los headers del
kernel, del release de [midlanx/core-generator](https://github.com/midlanx/core-generator) con su sha256 fijado: los
mismos de `make headers_install`, del mismo kernel que `midland-uapi`. Compilar la libc no pide un árbol del kernel.

```bash
just setup   # LLVM (tarball firmado), los headers del kernel, LLVM libc, libc++ y nuestra libc
just suite   # la libc, sus datos por hilo y las reglas duras
```

Una prueba, `uapi_fuente`, compara con el fuente del kernel lo que la libc copia y no está en los headers. Lo busca en
un clon de core-generator al lado de este repo (`../core-generator/ir/linux`) o en `MIDLANX_LINUX=<árbol del kernel>`;
sin él sale SKIP.

## El SDK

`just sdk` arma `midlanx-sdk-<versión>-x86_64-linux.tar.zst`: el sysroot, `libmidland-c.a`, `libmidlanx-core.a`, los
overlays de headers, un cross file de Meson y `check-isla`. Un proyecto en C o C++ con Meson compila contra la libc de Midland así:

```bash
meson setup build --cross-file midlanx-sdk-<versión>-x86_64-linux/share/meson/midlanx-x86_64.ini
```

Pide clang, lld y llvm 23 (`clang-23`, `llvm-ar-23`…) y nada más del host. Sólo ejecutables estáticos, y sólo Meson:
CMake no tiene soporte en Midland. Un programa que además tiene Rust de Midland ya trae su `midlanx-core`, y en un
binario va una sola: suma `--cross-file …/share/meson/con-rust.ini`.

## Qué cubre y qué no

Las funciones de C que piden Mesa, libc++, el runtime de Swift y Swift Foundation 6.3.3. Compilar Foundation para Midland
todavía no está hecho: lo medido es que no le falta ninguna función.

- **Usuarios y grupos** salen de `/etc/passwd` y `/etc/group`. Sin NSS: ni LDAP ni sssd.
- **Nombres de red:** `/etc/hosts` y DNS (`/etc/resolv.conf`). Sin mDNS (`.local`) ni `nsswitch.conf`.
- **Zona horaria:** `TZ`, `/etc/localtime` y `/usr/share/zoneinfo`, sin segundos intercalares.
- **`backtrace_symbols`** da direcciones, no nombres: un binario estático no tiene su tabla de símbolos en memoria.
- **Locale:** sólo "C".

## Cómo arranca Midland sin un círculo

El kernel nunca dependió de la libc; dependen de ella las herramientas que lo construyen (make, sh, clang, lld).
Esas herramientas corren la primera vez en otra máquina, y después sobre Midland mismo, con una libc cuya capa de
kernel sale del IR de [core-generator](https://github.com/midlanx/core-generator). La explicación completa está en
[docs/18-el-arranque-sin-circulo.md](docs/18-el-arranque-sin-circulo.md).

![Las etapas y la diferencia entre construir y correr](docs/img/18-el-arranque.svg)

## El runtime: un núcleo y dos contratos (pre-RFC, modo PoC)

Lo que un binario necesita además del kernel (arranque, memoria, hilos y locks, el fin, las fallas) se escribe una
sola vez, en Rust y sobre el kernel: el núcleo del runtime, hoy en `midlanx-core`. Encima hay dos contratos: el de
Midland (Rust, con ownership) y el de POSIX (la ABI de C, que es esta libc). La libc depende del runtime, nunca al
revés. El heap es uno solo por proceso: lo que pide Rust lo puede liberar C, y al revés.

**La semántica de POSIX no se filtra al núcleo** (William, 2026-12-02). POSIX trae obligaciones que el contrato de
Midland no quiere: un `pthread_t` para cualquier hilo (incluso los que no creó), los destructores de datos por hilo
repetidos hasta 4 veces, `fork` con locks tomados, `errno` por hilo, la cancelación y las señales asíncronas. El
núcleo tiene que **permitir** todo eso sin **imponérselo** a Midland (por ejemplo, el gancho de fin de hilo existe para
que la fachada POSIX corra sus destructores; un hilo de Midland no paga por ellos). **Si algo, por alguna razón, tiene
que imponerse sí o sí, va detrás de una feature, para apagarlo y no usarlo en Midland.**

Ver `CLAUDE.md`: las reglas, cómo está organizada la libc y las fallas de LLVM libc.
