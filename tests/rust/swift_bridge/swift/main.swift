// #24: prueba en ejecución del puente. Sale 0 si todo pasa, 1 si algo falla.
import MidlandBridge

// Sin print: print toma el lock de stdout (flockfile) y con la libc de hoy se cuelga (#35). Se
// escribe con write(2) desde el puente y el resultado sale por el código de salida.
func reportar(_ linea: String) {
  var l = linea + "\n"
  l.withUTF8 { b in _ = midland_test_write(b.baseAddress, b.count) }
}

var fallas = 0
let fdsAlEmpezar = midland_open_fd_count()
func chequear(_ ok: Bool, _ que: String) {
  reportar((ok ? "ok    " : "FALLA ") + que)
  if !ok { fallas += 1 }
}

// 1. Dueño único y préstamo: signal/take prestan el fd.
var numero: Int32 = -1
do {
  let e = try EventFD()
  numero = e.fd
  chequear(midland_fd_is_open(numero), "eventfd \(numero) abierto al crearlo")
  try e.signal(2)
  try e.signal(3)
  chequear(try e.take() == 5, "dos señales (2 y 3) se juntan en una lectura de 5")
  chequear(midland_fd_is_open(numero), "signal y take prestan: el fd sigue abierto")
  // Al salir del bloque, el deinit cierra el fd.
} catch {
  chequear(false, "EventFD: \(error)")
}
chequear(!midland_fd_is_open(numero), "al terminar el bloque, deinit lo cerró (fd \(numero))")

// 2. close() consume: cierra una sola vez (si cerrara dos, el segundo close daría EBADF y Rust
//    abortaría con mensaje), y después el valor ya no existe.
do {
  let e = try EventFD()
  let n = e.fd
  let r = e.close()
  chequear(r == 0 && !midland_fd_is_open(n), "close() cerró el fd \(n) y devolvió 0")
  // `e` ya no se puede usar: lo verifica el compilador (UsoDespuesDeConsumir.swift).
} catch {
  chequear(false, "EventFD: \(error)")
}

// 3. Mover el dueño: pasarlo a una función `consuming` transfiere el fd sin copiarlo.
func tomar(_ e: consuming EventFD) -> Int32 { e.fd } // al volver, el deinit de `e` cierra
do {
  let e = try EventFD()
  let n = tomar(e)
  chequear(!midland_fd_is_open(n), "mover a una función consuming: el nuevo dueño lo cerró (fd \(n))")
} catch {
  chequear(false, "EventFD: \(error)")
}

// 4. Muchos: ninguno queda abierto ni se cierra dos veces.
var numeros: [Int32] = []
for _ in 0..<1000 {
  let e = try! EventFD()
  numeros.append(e.fd)
}
chequear(numeros.allSatisfy { !midland_fd_is_open($0) }, "1000 EventFD creados y soltados: ninguno queda abierto")

let fdsAlTerminar = midland_open_fd_count()
chequear(fdsAlEmpezar >= 0 && fdsAlTerminar == fdsAlEmpezar, "/proc/self/fd: \(fdsAlEmpezar) fds al empezar, \(fdsAlTerminar) al terminar (1003 EventFD en el medio)")
reportar(fallas == 0 ? "swift_bridge: OK" : "swift_bridge: \(fallas) fallas")
midland_test_exit(fallas == 0 ? 0 : 1)
