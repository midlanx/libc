// #24, control negativo: si un fd se cerrara dos veces, no pasa en silencio. Se salta el tipo
// ~Copyable a propósito (el número crudo, como haría código C) y se cierra dos veces: el segundo
// close da EBADF y el lado Rust aborta con mensaje. La prueba espera que este programa muera.
import MidlandBridge

func reportar(_ linea: String) { // sin print: ver main.swift
  var l = linea + "\n"
  l.withUTF8 { b in _ = midland_test_write(b.baseAddress, b.count) }
}

// El abort tiene que verse (mensaje, exit 134) pero no dejar core dump en la distro.
if midland_test_no_coredump() != 0 {
  reportar("MAL: no se pudo apagar el core dump")
  midland_test_exit(1)
}
let fd = midland_eventfd_new()
reportar("cierro el fd \(fd) una vez: \(midland_fd_close(fd))")
reportar("y otra vez (tiene que abortar):")
_ = midland_fd_close(fd)
reportar("MAL: el doble cierre no abortó")
midland_test_exit(1)
