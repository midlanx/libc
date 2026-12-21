// #24: un tipo ~Copyable de Swift dueño de un eventfd de midland-kernel (Rust), por el ABI de C.
//
// ~Copyable: no se puede copiar; cada valor tiene un solo dueño. `deinit` cierra el fd cuando el
// dueño lo suelta; `close()` es `consuming`: después de llamarla el compilador no deja usar el
// valor (ver UsoDespuesDeConsumir.swift), y `discard self` evita que el deinit lo cierre de nuevo.
import MidlandBridge

struct KernelError: Error {
  let errno: Int32
}

struct EventFD: ~Copyable {
  let fd: Int32

  init() throws(KernelError) {
    let r = midland_eventfd_new()
    if r < 0 { throw KernelError(errno: -r) }
    fd = r
  }

  borrowing func signal(_ n: UInt64) throws(KernelError) {
    let r = midland_eventfd_signal(fd, n)
    if r < 0 { throw KernelError(errno: -r) }
  }

  borrowing func take() throws(KernelError) -> UInt64 {
    let r = midland_eventfd_take(fd)
    if r < 0 { throw KernelError(errno: Int32(-r)) }
    return UInt64(r)
  }

  /// Cierra y devuelve el error, si lo hubo. Consume el valor.
  consuming func close() -> Int32 {
    let r = midland_fd_close(fd)
    discard self
    return r
  }

  deinit {
    _ = midland_fd_close(fd)
  }
}
