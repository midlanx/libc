// #24: este archivo NO tiene que compilar. Usa un EventFD después de consumirlo con close(): el
// compilador de Swift lo rechaza ("'e' used after consume"). La prueba compila esto y espera el
// error.
func usoDespuesDeConsumir() throws(KernelError) {
  let e = try EventFD()
  _ = e.close()
  try e.signal(1) // error: 'e' used after consume
}

func copia() throws(KernelError) {
  let e = try EventFD()
  let f = e   // mueve, no copia
  try e.signal(1) // error: 'e' used after consume
  _ = f.close()
}
