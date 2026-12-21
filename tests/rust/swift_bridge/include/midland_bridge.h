// #24: lo que exporta rust/tests/swift_bridge por el ABI de C (ver src/lib.rs). Swift lo importa
// como el módulo MidlandBridge (module.modulemap).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Un eventfd nuevo: el que llama pasa a ser el dueño del fd. -errno si falla.
int32_t midland_eventfd_new(void);
// Presta el fd. 0 o -errno.
int32_t midland_eventfd_signal(int32_t fd, uint64_t n);
// Presta el fd. El contador (0 si no había señal) o -errno.
int64_t midland_eventfd_take(int32_t fd);
// Consume el fd: lo cierra exactamente una vez. Un doble cierre aborta con mensaje.
int32_t midland_fd_close(int32_t fd);
// Sólo para las pruebas.
bool midland_fd_is_open(int32_t fd);
// Sólo para las pruebas: cuántos fds tiene abiertos el proceso (/proc/self/fd).
int32_t midland_open_fd_count(void);
// Sólo para las pruebas: write(2) sobre el fd 1, sin stdio; y exit con un código.
int32_t midland_test_write(const uint8_t *buf, size_t len);
_Noreturn void midland_test_exit(int32_t code);
// Sólo para el control negativo: que el abort no deje core dump (PR_SET_DUMPABLE = 0).
int32_t midland_test_no_coredump(void);
