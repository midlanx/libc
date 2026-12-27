// <fts.h> (BSD): recorrer un árbol de archivos. LLVM libc 22.1.8 no lo trae. Los valores son los de BSD y glibc.
// Ver src/fts.c.
#pragma once

#include <__llvm-libc-common.h>
#include <stddef.h>
#include <sys/stat.h>
#include <sys/types.h>

typedef struct _ftsent {
  struct _ftsent *fts_cycle;  // en FTS_DC: el directorio de más arriba que es este mismo
  struct _ftsent *fts_parent;
  struct _ftsent *fts_link;   // el siguiente del mismo directorio
  long fts_number;            // del que llama
  void *fts_pointer;          // del que llama
  char *fts_accpath;          // la ruta con la que se abre (igual a fts_path: nunca se cambia de directorio)
  char *fts_path;             // la ruta desde el argumento de fts_open
  int fts_errno;              // en FTS_DNR, FTS_ERR y FTS_NS
  size_t fts_pathlen;
  size_t fts_namelen;
  ino_t fts_ino;
  dev_t fts_dev;
  nlink_t fts_nlink;
  short fts_level;            // FTS_ROOTLEVEL para los argumentos
  unsigned short fts_info;
  unsigned short fts_instr;   // lo que pidió fts_set
  struct stat *fts_statp;
  char *fts_name;
} FTSENT;

typedef struct __midland_fts FTS;

// Opciones de fts_open.
#define FTS_COMFOLLOW 0x0001 // seguir los enlaces de los argumentos
#define FTS_LOGICAL 0x0002   // seguir todos los enlaces
#define FTS_NOCHDIR 0x0004   // no cambiar de directorio: siempre es así
#define FTS_NOSTAT 0x0008    // el que llama no necesita fts_statp
#define FTS_PHYSICAL 0x0010  // no seguir enlaces
#define FTS_SEEDOT 0x0020    // devolver también "." y ".."
#define FTS_XDEV 0x0040      // no pasar a otro sistema de archivos

#define FTS_ROOTPARENTLEVEL (-1)
#define FTS_ROOTLEVEL 0

// fts_info.
#define FTS_D 1        // directorio, antes de su contenido
#define FTS_DC 2       // directorio que hace un ciclo
#define FTS_DEFAULT 3  // otro tipo de archivo
#define FTS_DNR 4      // directorio que no se pudo leer
#define FTS_DOT 5      // "." o ".."
#define FTS_DP 6       // directorio, después de su contenido
#define FTS_ERR 7      // error
#define FTS_F 8        // archivo común
#define FTS_INIT 9     // interno
#define FTS_NS 10      // stat falló
#define FTS_NSOK 11    // no se pidió stat
#define FTS_SL 12      // enlace simbólico
#define FTS_SLNONE 13  // enlace simbólico que no apunta a nada

// fts_set.
#define FTS_AGAIN 1
#define FTS_FOLLOW 2
#define FTS_NOINSTR 3
#define FTS_SKIP 4

__BEGIN_C_DECLS

FTS *fts_open(char *const *, int, int (*)(const FTSENT **, const FTSENT **));
FTSENT *fts_read(FTS *);
int fts_set(FTS *, FTSENT *, int);
int fts_close(FTS *);

__END_C_DECLS
