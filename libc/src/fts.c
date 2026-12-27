// fts_open, fts_read, fts_set y fts_close (BSD), que LLVM libc 22.1.8 no tiene. Las usa Swift Foundation para copiar y
// borrar directorios.
//
// Nunca cambia de directorio, ni sin FTS_NOCHDIR: el directorio actual es de todo el proceso, y otro hilo lo vería
// moverse. Cada directorio se lee entero al entrar y se cierra: la profundidad no gasta descriptores.
//
// Una ruta de más de PATH_MAX (4096) no se puede abrir y sale FTS_NS con ENAMETOOLONG.

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <fts.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct __midland_fts {
  int options;
  int (*compare)(const FTSENT **, const FTSENT **);
  FTSENT *pending; // lo próximo a devolver: una lista por fts_link
  FTSENT *current; // lo último que se devolvió
  FTSENT root;     // el padre de los argumentos
};

// Un bloque por entrada: la FTSENT, su stat, la ruta y, al final de la ruta, el nombre.
struct node {
  FTSENT e;
  struct stat st;
  char path[];
};

static FTSENT *new_entry(FTSENT *parent, const char *name) {
  size_t namelen = strlen(name);
  // Los argumentos entran como vienen; lo demás, padre/nombre, sin repetir la barra de "/".
  size_t base = 0;
  bool slash = false;
  if (parent->fts_level != FTS_ROOTPARENTLEVEL) {
    base = parent->fts_pathlen;
    slash = base > 0 && parent->fts_path[base - 1] != '/';
  }
  size_t len = base + slash + namelen;
  struct node *n = calloc(1, sizeof *n + len + 1);
  if (n == nullptr)
    return nullptr;
  if (base > 0)
    memcpy(n->path, parent->fts_path, base);
  if (slash)
    n->path[base] = '/';
  memcpy(n->path + base + slash, name, namelen + 1);
  n->e.fts_parent = parent;
  n->e.fts_level = (short)(parent->fts_level + 1);
  n->e.fts_path = n->e.fts_accpath = n->path;
  n->e.fts_pathlen = len;
  n->e.fts_name = n->path + base + slash;
  n->e.fts_namelen = namelen;
  n->e.fts_statp = &n->st;
  n->e.fts_instr = FTS_NOINSTR;
  if (n->e.fts_level == FTS_ROOTLEVEL) {
    // Como BSD: el nombre de un argumento es su última parte ("a/b/" → "b/").
    char *cut = strrchr(n->path, '/');
    if (cut != nullptr && (cut != n->path || cut[1] != '\0')) {
      n->e.fts_name = cut + 1;
      n->e.fts_namelen = strlen(cut + 1);
    }
  }
  return &n->e;
}

static void free_list(FTSENT *e) {
  while (e != nullptr) {
    FTSENT *next = e->fts_link;
    free(e);
    e = next;
  }
}

static bool is_dot(const char *s) { return s[0] == '.' && (s[1] == '\0' || (s[1] == '.' && s[2] == '\0')); }

// Llena el stat y decide fts_info.
static unsigned short classify(FTSENT *e, bool follow) {
  struct stat *st = e->fts_statp;
  if (follow) {
    if (stat(e->fts_path, st) != 0) {
      int err = errno;
      if (lstat(e->fts_path, st) == 0) {
        errno = 0;
        if (S_ISLNK(st->st_mode))
          return FTS_SLNONE;
      }
      e->fts_errno = err;
      memset(st, 0, sizeof *st);
      return FTS_NS;
    }
  } else if (lstat(e->fts_path, st) != 0) {
    e->fts_errno = errno;
    memset(st, 0, sizeof *st);
    return FTS_NS;
  }
  e->fts_dev = st->st_dev;
  e->fts_ino = st->st_ino;
  e->fts_nlink = st->st_nlink;
  if (S_ISDIR(st->st_mode)) {
    if (e->fts_level > FTS_ROOTLEVEL && is_dot(e->fts_name))
      return FTS_DOT;
    for (FTSENT *p = e->fts_parent; p->fts_level >= FTS_ROOTLEVEL; p = p->fts_parent)
      if (p->fts_ino == e->fts_ino && p->fts_dev == e->fts_dev) {
        e->fts_cycle = p;
        return FTS_DC;
      }
    return FTS_D;
  }
  if (S_ISLNK(st->st_mode))
    return FTS_SL;
  return S_ISREG(st->st_mode) ? FTS_F : FTS_DEFAULT;
}

static FTSENT *sort_list(FTS *f, FTSENT *list, size_t n) {
  if (f->compare == nullptr || n < 2)
    return list;
  const FTSENT **v = malloc(n * sizeof *v);
  if (v == nullptr)
    return list; // sin memoria, sin orden: BSD hace lo mismo
  size_t i = 0;
  for (FTSENT *e = list; e != nullptr; e = e->fts_link)
    v[i++] = e;
  qsort(v, n, sizeof *v, (int (*)(const void *, const void *))f->compare);
  for (i = 0; i + 1 < n; i++)
    ((FTSENT *)v[i])->fts_link = (FTSENT *)v[i + 1];
  ((FTSENT *)v[n - 1])->fts_link = nullptr;
  list = (FTSENT *)v[0];
  free(v);
  return list;
}

// El contenido de un directorio. Si no se pudo leer, deja el error en dir->fts_errno y devuelve lo leído.
static FTSENT *read_dir(FTS *f, FTSENT *dir) {
  // O_NOFOLLOW si no se siguen enlaces: que no lo cambien por un enlace entre el stat y esto.
  bool follow = (f->options & FTS_LOGICAL) || dir->fts_instr == FTS_FOLLOW ||
                (dir->fts_level == FTS_ROOTLEVEL && (f->options & FTS_COMFOLLOW));
  int fd = open(dir->fts_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC | (follow ? 0 : O_NOFOLLOW));
  DIR *d = fd < 0 ? nullptr : fdopendir(fd);
  if (d == nullptr) {
    dir->fts_errno = errno;
    if (fd >= 0)
      close(fd);
    return nullptr;
  }
  FTSENT *first = nullptr, **last = &first;
  size_t n = 0;
  for (;;) {
    errno = 0;
    struct dirent *ent = readdir(d);
    if (ent == nullptr) {
      dir->fts_errno = errno;
      break;
    }
    if (is_dot(ent->d_name) && !(f->options & FTS_SEEDOT))
      continue;
    FTSENT *e = new_entry(dir, ent->d_name);
    if (e == nullptr) {
      dir->fts_errno = ENOMEM;
      break;
    }
    // FTS_NOSTAT vale sólo para lo que seguro no es un directorio ni un enlace: para bajar hace falta el stat.
    if ((f->options & FTS_NOSTAT) && ent->d_type != DT_DIR && ent->d_type != DT_LNK && ent->d_type != DT_UNKNOWN) {
      e->fts_info = FTS_NSOK;
      e->fts_ino = ent->d_ino;
    } else {
      e->fts_info = classify(e, f->options & FTS_LOGICAL);
    }
    *last = e;
    last = &e->fts_link;
    n++;
  }
  closedir(d);
  return sort_list(f, first, n);
}

FTS *fts_open(char *const *argv, int options, int (*compare)(const FTSENT **, const FTSENT **)) {
  constexpr int all = FTS_COMFOLLOW | FTS_LOGICAL | FTS_NOCHDIR | FTS_NOSTAT | FTS_PHYSICAL | FTS_SEEDOT | FTS_XDEV;
  bool logical = options & FTS_LOGICAL, physical = options & FTS_PHYSICAL;
  if ((options & ~all) || logical == physical || *argv == nullptr) {
    errno = EINVAL;
    return nullptr;
  }
  FTS *f = calloc(1, sizeof *f);
  if (f == nullptr)
    return nullptr;
  f->options = options;
  f->compare = compare;
  f->root.fts_level = FTS_ROOTPARENTLEVEL;
  FTSENT **last = &f->pending;
  size_t n = 0;
  for (; *argv != nullptr; argv++, n++) {
    FTSENT *e = **argv == '\0' ? (errno = ENOENT, nullptr) : new_entry(&f->root, *argv);
    if (e == nullptr) {
      int err = errno;
      fts_close(f);
      errno = err;
      return nullptr;
    }
    e->fts_info = classify(e, options & (FTS_LOGICAL | FTS_COMFOLLOW));
    *last = e;
    last = &e->fts_link;
  }
  f->pending = sort_list(f, f->pending, n);
  return f;
}

// Devuelve la próxima entrada, o nullptr con errno 0 al terminar.
FTSENT *fts_read(FTS *f) {
  FTSENT *cur = f->current;
  if (cur != nullptr) {
    unsigned short instr = cur->fts_instr;
    if (instr == FTS_AGAIN) {
      cur->fts_instr = FTS_NOINSTR;
      cur->fts_errno = 0;
      cur->fts_info = classify(cur, f->options & FTS_LOGICAL);
      return cur;
    }
    if (instr == FTS_FOLLOW && (cur->fts_info == FTS_SL || cur->fts_info == FTS_SLNONE)) {
      cur->fts_errno = 0;
      cur->fts_info = classify(cur, true);
      if (cur->fts_info != FTS_D)
        cur->fts_instr = FTS_NOINSTR; // si es un directorio, read_dir tiene que saber que se siguió
      return cur;
    }
    if (cur->fts_info == FTS_D) {
      bool other_fs = false;
      if (f->options & FTS_XDEV) {
        FTSENT *top = cur;
        while (top->fts_level > FTS_ROOTLEVEL)
          top = top->fts_parent;
        other_fs = top->fts_dev != cur->fts_dev;
      }
      FTSENT *children = nullptr;
      if (instr != FTS_SKIP && !other_fs) {
        children = read_dir(f, cur);
        if (children == nullptr && cur->fts_errno != 0) {
          cur->fts_instr = FTS_NOINSTR;
          cur->fts_info = FTS_DNR;
          return cur;
        }
      }
      cur->fts_instr = FTS_NOINSTR;
      if (children != nullptr)
        return f->current = children;
      cur->fts_info = FTS_DP;
      return cur;
    }
    // Lo que sigue en el mismo directorio o, si era lo último, el directorio mismo, ya recorrido.
    FTSENT *next = cur->fts_link;
    FTSENT *parent = cur->fts_parent;
    free(cur);
    f->current = nullptr;
    if (next != nullptr)
      return f->current = next;
    if (parent->fts_level == FTS_ROOTPARENTLEVEL) {
      errno = 0;
      return nullptr;
    }
    parent->fts_info = parent->fts_errno != 0 ? FTS_ERR : FTS_DP; // leído a medias: no pasa en silencio
    return f->current = parent;
  }
  f->current = f->pending;
  f->pending = nullptr;
  if (f->current == nullptr)
    errno = 0;
  return f->current;
}

int fts_set(FTS *, FTSENT *e, int instr) {
  if (instr != 0 && instr != FTS_AGAIN && instr != FTS_FOLLOW && instr != FTS_NOINSTR && instr != FTS_SKIP) {
    errno = EINVAL;
    return 1;
  }
  e->fts_instr = (unsigned short)(instr == 0 ? FTS_NOINSTR : instr);
  return 0;
}

int fts_close(FTS *f) {
  free_list(f->pending);
  // La actual, sus hermanas que faltaban y, para arriba, lo mismo en cada nivel.
  for (FTSENT *e = f->current; e != nullptr && e->fts_level >= FTS_ROOTLEVEL;) {
    FTSENT *parent = e->fts_parent;
    free_list(e);
    e = parent;
  }
  free(f);
  return 0;
}
