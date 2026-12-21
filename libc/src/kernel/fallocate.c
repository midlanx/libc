// posix_fallocate: devuelve el código de error y no toca errno (por eso midland_syscall6 crudo).
//
// glibc emula la reserva escribiendo bloques cuando el sistema de archivos no soporta
// fallocate(2). Acá no: se devuelve EOPNOTSUPP tal cual. Emular es política, y el caso (un fs sin
// fallocate) no aparece en lo que construimos; si aparece, se agrega con su test.
#include <errno.h>
#include <fcntl.h>
#include <sys/syscall.h>

#include "internal/syscall_ret.h"

int posix_fallocate(int fd, off_t offset, off_t len) {
  // POSIX pide EINVAL para len <= 0 (el kernel también lo da para len == 0, pero no para offset
  // negativo en todos los fs).
  if (offset < 0 || len <= 0)
    return EINVAL;
  long r = midland_syscall6(SYS_fallocate, fd, 0 /* modo: reservar y extender */, offset, len, 0, 0);
  return r < 0 ? (int)-r : 0;
}
