// <syscall.h>: LLVM libc 22.1.8 no lo trae. Es el alias histórico de <sys/syscall.h> (los SYS_*);
// libdispatch lo incluye con este nombre.
#pragma once

#include <sys/syscall.h>
