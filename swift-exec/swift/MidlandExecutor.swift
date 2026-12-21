// Los ejecutores de Swift Concurrency sobre hilos de Midland (RFC 0001 §11, paso 4).
//
// Swift 6.3.3 deja elegir los ejecutores del programa sin parchear el runtime: SILGen busca
// `DefaultExecutorFactory` en el módulo principal (lib/SILGen/SILGen.cpp:519-560) y el `main`
// asíncrono llama a `_createExecutors(factory:)` (Executor.swift:609-615). Desde ahí:
// - `swift_task_enqueueGlobalImpl` → `Task.defaultExecutor.enqueue` (ExecutorImpl.swift:80-86);
// - `swift_task_enqueueMainExecutorImpl` → `MainActor.executor.enqueue` (:66-77);
// - `swift_task_asyncMainDrainQueueImpl` → `MainActor.executor.run()` (:24-36): sin `dispatch_main`;
// - `Task.sleep` → el `SchedulingExecutor` de `defaultExecutor` (TaskSleep.swift:274-288).
// Es SPI experimental (`@_spi(ExperimentalCustomExecutors)` y `@_spi(ExperimentalScheduling)`): si
// cambia, deja de compilar.
//
// Este archivo va en el módulo principal de la app (la typealias tiene que estar ahí).
@_spi(ExperimentalCustomExecutors) @_spi(ExperimentalScheduling) import _Concurrency
import MidlandExec

typealias DefaultExecutorFactory = MidlandExecutorFactory

struct MidlandExecutorFactory: ExecutorFactory {
  static let mainExecutor: any MainExecutor = MidlandMainExecutor()
  static let defaultExecutor: any TaskExecutor = MidlandGlobalExecutor()
}

@inline(__always) func puntero(_ job: consuming ExecutorJob) -> UnsafeMutableRawPointer {
  unsafe unsafeBitCast(UnownedJob(job), to: UnsafeMutableRawPointer.self)
}

/// Los nanosegundos de un `Duration` (los relojes de la stdlib usan `Duration`). Satura: un plazo que
/// no entra en 64 bits (más de ~584 años) queda en UInt64.max, nunca da la vuelta a uno corto.
func nanosegundos<C: Clock>(_ d: C.Duration, _ clock: C) -> UInt64 {
  guard let dur = d as? Swift.Duration else { fatalError("MidlandGlobalExecutor: reloj sin Duration") }
  let (s, a) = dur.components
  if s < 0 || (s == 0 && a <= 0) { return 0 }
  let (porSeg, o1) = UInt64(s).multipliedReportingOverflow(by: 1_000_000_000)
  let (total, o2) = porSeg.addingReportingOverflow(UInt64(a / 1_000_000_000))
  return (o1 || o2) ? UInt64.max : total
}

/// La cola global: la corren los hilos de Midland (uno por CPU).
final class MidlandGlobalExecutor: TaskExecutor, SchedulingExecutor, @unchecked Sendable {
  func enqueue(_ job: consuming ExecutorJob) {
    unsafe midland_exec_push_global(puntero(job))
  }
  func enqueue<C: Clock>(_ job: consuming ExecutorJob, after delay: C.Duration, tolerance: C.Duration?, clock: C) {
    unsafe midland_exec_push_delay(nanosegundos(delay, clock), puntero(job))
  }
  func enqueue<C: Clock>(_ job: consuming ExecutorJob, at instant: C.Instant, tolerance: C.Duration?, clock: C) {
    unsafe midland_exec_push_delay(nanosegundos(clock.now.duration(to: instant), clock), puntero(job))
  }
}

/// La cola del principal: la corre el hilo del `main` de Swift (un hilo de Midland), en `run()`.
final class MidlandMainExecutor: MainExecutor, @unchecked Sendable {
  func enqueue(_ job: consuming ExecutorJob) {
    unsafe midland_exec_push_main(puntero(job))
  }
  func run() throws {
    while true {
      let p = unsafe midland_exec_take_main()
      unsafe unsafeBitCast(p, to: UnownedJob.self).runSynchronously(on: self.asUnownedSerialExecutor())
    }
  }
  func stop() { fatalError("MidlandMainExecutor: no se detiene (el proceso termina con exit)") }
  /// La comprobación de aislamiento que el runtime llama cuando no puede decidir por identidad del
  /// ejecutor (Actor.cpp:500-560, 575-660). El runtime de Linux no sirve acá para "el principal":
  /// Thread::onMainThread() compara con el hilo del crt1 (lib/Threading/Linux.cpp:51-53), y el
  /// main de Swift corre en otro hilo, de Midland. Se decide por el hilo de run().
  func checkIsolated() {
    if !midland_exec_es_hilo_main() {
      fatalError("MidlandMainExecutor.checkIsolated: no es el hilo del main de Swift")
    }
  }
  func isIsolatingCurrentContext() -> Bool? { midland_exec_es_hilo_main() }
}

// ---- esperar un fd sin bloquear el hilo ----

/// La continuación de una espera, del lado de C (`ctx` de midland_exec_esperar_fd).
final class EsperaFd {
  let c: UnsafeContinuation<UInt32, Never>
  init(_ c: UnsafeContinuation<UInt32, Never>) { self.c = c }
}

/// Suspende la tarea hasta que `fd` tenga `eventos` (los de epoll: EPOLLIN = 1, EPOLLHUP = 0x10…) y
/// devuelve los que tuvo. No bloquea ningún hilo: el fd entra al epoll del principal, y su hilo, que
/// mientras tanto sigue corriendo los jobs del MainActor, reanuda la tarea cuando el kernel avisa.
/// Una espera por fd a la vez; un error de registro (EBADF, EBUSY…) es fatal (ruidoso).
func midlandEsperarFd(_ fd: Int32, eventos: UInt32) async -> UInt32 {
  await withUnsafeContinuation { (c: UnsafeContinuation<UInt32, Never>) in
    let ctx = Unmanaged.passRetained(EsperaFd(c)).toOpaque()
    let r = unsafe midland_exec_esperar_fd(fd, eventos, { ctx, eventos in
      let e = unsafe Unmanaged<EsperaFd>.fromOpaque(ctx!).takeRetainedValue()
      e.c.resume(returning: eventos)
    }, ctx)
    if r != 0 {
      unsafe Unmanaged<EsperaFd>.fromOpaque(ctx).release()
      fatalError("midland_exec_esperar_fd(\(fd)): \(r)")
    }
  }
}
