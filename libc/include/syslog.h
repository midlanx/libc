// <syslog.h>: LLVM libc 22.1.8 no lo trae. Mesa lo usa con MESA_LOG=syslog (util/log.c).
//
// Manda datagramas al socket /dev/log (donde escucha journald, o rsyslog). Si el socket no
// existe, el mensaje se descarta: syslog() no tiene forma de reportar errores. LOG_CONS (escribir
// a la consola si falla) no está implementado.
#pragma once

#include <__llvm-libc-common.h>
#include <stdarg.h>

// Prioridades (syslog(3)).
#define LOG_EMERG 0
#define LOG_ALERT 1
#define LOG_CRIT 2
#define LOG_ERR 3
#define LOG_WARNING 4
#define LOG_NOTICE 5
#define LOG_INFO 6
#define LOG_DEBUG 7
#define LOG_PRIMASK 0x07

// Facilities.
#define LOG_KERN (0 << 3)
#define LOG_USER (1 << 3)
#define LOG_DAEMON (3 << 3)
#define LOG_LOCAL0 (16 << 3)
#define LOG_LOCAL7 (23 << 3)
#define LOG_FACMASK 0x03f8

// Opciones de openlog.
#define LOG_PID 0x01
#define LOG_CONS 0x02
#define LOG_ODELAY 0x04
#define LOG_NDELAY 0x08
#define LOG_NOWAIT 0x10
#define LOG_PERROR 0x20

#define LOG_MASK(pri) (1 << (pri))
#define LOG_UPTO(pri) ((1 << ((pri) + 1)) - 1)

__BEGIN_C_DECLS

void openlog(const char *, int, int) __NOEXCEPT;
void syslog(int, const char *, ...) __NOEXCEPT;
void vsyslog(int, const char *, va_list) __NOEXCEPT;
void closelog(void) __NOEXCEPT;
int setlogmask(int) __NOEXCEPT;

__END_C_DECLS
