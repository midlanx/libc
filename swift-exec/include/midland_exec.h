// El ejecutor de Swift Concurrency sobre hilos de Midland (src/lib.rs): lo que ve el lado de Swift
// (swift/MidlandExecutor.swift) y lo que usan las pruebas (rust/tests/swift_exec).
#pragma once
#include <stddef.h>
#include <stdint.h>
// Un job a la cola global (lo corren los hilos de Midland con el ejecutor genérico).
void midland_exec_push_global(void *job);
// Un job a la cola global cuando pasen `ns` nanosegundos (CLOCK_MONOTONIC).
void midland_exec_push_delay(uint64_t ns, void *job);
// Un job a la cola del principal, y el próximo de esa cola (bloquea hasta que haya).
void midland_exec_push_main(void *job);
void *midland_exec_take_main(void);
// ¿El que llama es el hilo del main de Swift (el de MidlandMainExecutor.run())?
_Bool midland_exec_es_hilo_main(void);
// ¿tid es uno de los hilos del ejecutor (trabajadores, plazos, main de Swift)?
_Bool midland_exec_es_propio(int32_t tid);
// El envp que el crt1 le pasó al main de C (Swift sin Foundation no tiene el entorno).
char **midland_exec_envp(void);

// Para las pruebas:
// cuántos jobs entraron por midland_exec_push_delay desde que arrancó el proceso;
uint32_t midland_exec_plazos(void);
// cuántos hilos del proceso no son del ejecutor (los imprime a stderr), -1 si no se pudo leer /proc;
int32_t midland_exec_hilos_ajenos(void);
// bytes usados, como máximo, de la pila del hilo del main de Swift.
size_t midland_exec_pila_main_usada(void);

// Espera, sin bloquear ningún hilo, a que fd tenga `eventos` (los de epoll: EPOLLIN = 1): cuando los
// tiene, el hilo del main de Swift (el de MidlandMainExecutor.run(), que duerme en epoll) llama
// cb(ctx, eventos) una vez, fuera de un job. Una espera por fd a la vez. 0, -EBUSY (el fd ya tiene una),
// -ENOSPC (64 pendientes) o el -errno de epoll_ctl. Desde Swift: midlandEsperarFd (MidlandExecutor.swift).
typedef void (*midland_exec_fd_cb)(void *ctx, uint32_t eventos);
int32_t midland_exec_esperar_fd(int32_t fd, uint32_t eventos, midland_exec_fd_cb cb, void *ctx);
