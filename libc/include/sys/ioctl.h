// Overlay sobre el <sys/ioctl.h> de LLVM libc: agrega _IO, _IOR, _IOW, _IOWR, _IOC_* y demás.
//
// LLVM libc sólo define TIOCGETD y FIONREAD (sys-ioctl-macros.h: "TODO: finish defining these").
// La codificación de los números de ioctl es UAPI: <asm/ioctl.h> es la del kernel.
//
// Sobre "conflicting types for 'ioctl'": no se arregla acá. LLVM libc declara
// `int ioctl(int, unsigned long, ...)` (la forma glibc/FreeBSD). El choque viene de
// libdrm tests/nouveau/threaded.c, que redefine ioctl para interponerlo y, fuera de
// __GLIBC__/__FreeBSD__, usa `int request` (la forma musl). Es un test de libdrm, no entra en
// radv; la solución es no construirlo (libdrm: tests=false). Cambiar el prototipo acá rompería
// los números DRM_IOCTL_* con el bit 31 puesto.
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <sys/ioctl.h>
#pragma clang diagnostic pop

#include <asm/ioctl.h>
// Los ioctls de terminal y de colas (TIOCOUTQ, TIOCINQ, FIONBIO…), como el <sys/ioctl.h> de glibc
// (bits/ioctls.h → asm/ioctls.h). Los pide libdispatch (src/event/event_epoll.c).
#include <asm/ioctls.h>
