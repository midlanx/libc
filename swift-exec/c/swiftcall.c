// El puente de convención de llamada: swift_job_run usa la de Swift (SWIFT_CC(swift) = swiftcall),
// que Rust no tiene. Los hilos de Midland del ejecutor (src/lib.rs) corren cada job global por acá,
// con el ejecutor genérico, como hace el ejecutor de libdispatch (GlobalExecutor.cpp:120).
#include <stdint.h>

// SerialExecutorRef (swift/ABI/Executor.h): dos palabras; el genérico es {nullptr, 0}.
typedef struct { void *identity; uintptr_t implementation; } SerialExecutorRef;
extern __attribute__((swiftcall)) void swift_job_run(void *job, SerialExecutorRef executor);

void midland_exec_run_job(void *job) {
  SerialExecutorRef g = {0, 0};
  swift_job_run(job, g);
}
