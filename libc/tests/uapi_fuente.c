// Las copias de la UAPI que no tienen header UAPI instalado (L2): MNT_*, UMOUNT_NOFOLLOW, MSG_* y SOCK_* son del
// kernel pero viven en headers que no se instalan (include/linux/fs.h, socket.h, net.h). La libc los copia (o, en
// SOCK_*, los define como el kernel) y este test los compara con el FUENTE del kernel fijado: argv[1] es la raíz del
// árbol (el mismo del que sale 'make headers_install'; 'just libc' lo pasa). Sin árbol, sale con 77 (SKIP) y lo
// dice: un test que no puede correr nunca cuenta como OK.
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/socket.h>

struct item {
  const char *archivo;  // dentro del árbol del kernel
  const char *nombre;
  long long valor;      // el de la libc
};

// El kernel define SOCK_CLOEXEC y SOCK_NONBLOCK como O_CLOEXEC y O_NONBLOCK: se resuelven con los de la libc, que
// salen del UAPI (linux/fcntl.h).
static const struct item resueltos[] = {{"", "O_CLOEXEC", O_CLOEXEC}, {"", "O_NONBLOCK", O_NONBLOCK}};

#define I(f, n) {f, #n, (long long)(n)}
static const struct item items[] = {
    I("include/linux/fs.h", MNT_FORCE),
    I("include/linux/fs.h", MNT_DETACH),
    I("include/linux/fs.h", MNT_EXPIRE),
    I("include/linux/fs.h", UMOUNT_NOFOLLOW),
    I("include/linux/socket.h", MSG_NOSIGNAL),
    I("include/linux/socket.h", MSG_DONTWAIT),
    I("include/linux/socket.h", MSG_CMSG_CLOEXEC),
    I("include/linux/net.h", SOCK_CLOEXEC),
    I("include/linux/net.h", SOCK_NONBLOCK),
};

// El valor del primer '#define nombre valor' del archivo, o -1 si no está (los valores de acá son no negativos).
static long long valor_en_fuente(const char *ruta, const char *nombre) {
  FILE *f = fopen(ruta, "r");
  if (f == nullptr) {
    printf("FALLA: no se puede abrir %s\n", ruta);
    return -2;
  }
  char linea[512];
  size_t n = strlen(nombre);
  long long v = -1;
  while (fgets(linea, sizeof linea, f) != nullptr) {
    const char *p = linea;
    if (*p++ != '#')
      continue;
    while (*p == ' ' || *p == '\t')
      p++;
    if (strncmp(p, "define", 6) != 0)
      continue;
    p += 6;
    while (*p == ' ' || *p == '\t')
      p++;
    if (strncmp(p, nombre, n) != 0 || (p[n] != ' ' && p[n] != '\t'))
      continue;
    p += n;
    while (*p == ' ' || *p == '\t')
      p++;
    char *fin;
    v = (long long)strtoull(p, &fin, 0);
    if (fin == p) {  // no es un número: un nombre (O_CLOEXEC)
      v = -3;
      for (unsigned i = 0; i < sizeof resueltos / sizeof resueltos[0]; i++) {
        size_t m = strlen(resueltos[i].nombre);
        if (strncmp(p, resueltos[i].nombre, m) == 0 && (p[m] == '\0' || p[m] == ' ' || p[m] == '\t' || p[m] == '\n'))
          v = resueltos[i].valor;
      }
    }
    break;
  }
  fclose(f);
  return v;
}

int main(int argc, char **argv) {
  if (argc < 2 || argv[1][0] == '\0') {
    printf("SKIP: sin el árbol del kernel (-Dkernel_src, o MIDLANX_LINUX en 'just libc'): no se pudo comparar\n");
    return 77;
  }
  int fallas = 0;
  for (unsigned i = 0; i < sizeof items / sizeof items[0]; i++) {
    char ruta[1024];
    snprintf(ruta, sizeof ruta, "%s/%s", argv[1], items[i].archivo);
    long long k = valor_en_fuente(ruta, items[i].nombre);
    if (k != items[i].valor) {
      printf("FALLA: %s: la libc dice %#llx, %s dice %#llx (-1: sin definir, -2: sin archivo, -3: no se pudo resolver)\n",
             items[i].nombre, items[i].valor, items[i].archivo, k);
      fallas++;
    }
  }
  if (fallas != 0)
    return 1;
  printf("uapi_fuente: %zu copias iguales al fuente del kernel en %s\n", sizeof items / sizeof items[0], argv[1]);
  return 0;
}
