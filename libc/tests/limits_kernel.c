// <limits.h> incluye <linux/limits.h> entero, pero ARG_MAX, LINK_MAX y NR_OPEN no son invariantes en Linux (varían con
// la pila, con el sistema de archivos y con el kernel): tienen que quedar sin definir, aunque el programa incluya
// <linux/limits.h> antes o después (glibc: bits/local_lim.h). PATH_MAX, NAME_MAX y PIPE_BUF sí quedan.
#include <linux/limits.h>  // antes: el guard del kernel no puede volver a definirlos después de <limits.h>

#include <limits.h>

#include <stdio.h>
#include <unistd.h>

#include <linux/limits.h>  // después

#if defined(ARG_MAX) || defined(LINK_MAX) || defined(NR_OPEN)
#error "limits.h no puede exponer ARG_MAX, LINK_MAX ni NR_OPEN (no son invariantes en Linux)"
#endif
#if !defined(PATH_MAX) || !defined(NAME_MAX) || !defined(PIPE_BUF)
#error "limits.h tiene que seguir exponiendo PATH_MAX, NAME_MAX y PIPE_BUF (invariantes del kernel)"
#endif

int main(void) {
  // El máximo de fds se pregunta en tiempo de ejecución: NR_OPEN (1024) no lo es.
  long open_max = sysconf(_SC_OPEN_MAX);
  if (open_max <= 0) {
    printf("FALLA: sysconf(_SC_OPEN_MAX) = %ld\n", open_max);
    return 1;
  }
  printf("limits_kernel: sin ARG_MAX, LINK_MAX ni NR_OPEN; PATH_MAX=%d NAME_MAX=%d PIPE_BUF=%d, sysconf(_SC_OPEN_MAX)=%ld\n",
         PATH_MAX, NAME_MAX, PIPE_BUF, open_max);
  return 0;
}
