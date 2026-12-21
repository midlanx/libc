// basename y dirname con semántica POSIX (<libgen.h>): modifican su argumento y pueden devolver
// un puntero a él o a una cadena estática. NO es el basename GNU de <string.h> (que no modifica).
//
//   path        dirname   basename
//   "/usr/lib"  "/usr"    "lib"
//   "/usr/"     "/"       "usr"
//   "usr"       "."       "usr"
//   "/"         "/"       "/"
//   "."  ".."   "."       "." ".."
//   nullptr, "" "."       "."

#include <libgen.h>
#include <string.h>

static char dot[] = ".";

// Recorta las barras finales, sin tocar una raíz "/" sola.
static size_t trim_trailing(const char *path, size_t len) {
  while (len > 1 && path[len - 1] == '/')
    len--;
  return len;
}

char *basename(char *path) {
  if (path == nullptr || path[0] == '\0')
    return dot;
  size_t len = trim_trailing(path, strlen(path));
  if (len == 1 && path[0] == '/') {
    path[1] = '\0';  // "//" -> "/"
    return path;      // la raíz es su propio basename
  }
  path[len] = '\0';
  char *slash = strrchr(path, '/');
  return slash != nullptr ? slash + 1 : path;
}

char *dirname(char *path) {
  if (path == nullptr || path[0] == '\0')
    return dot;
  size_t len = trim_trailing(path, strlen(path));
  if (len == 1 && path[0] == '/') {
    path[1] = '\0';
    return path;
  }
  path[len] = '\0';
  char *slash = strrchr(path, '/');
  if (slash == nullptr)
    return dot;
  // Sacar el último componente y las barras que lo separan del resto.
  size_t end = (size_t)(slash - path);
  while (end > 0 && path[end - 1] == '/')
    end--;
  if (end == 0) {
    path[1] = '\0';  // "/usr" -> "/"
    return path;
  }
  path[end] = '\0';
  return path;
}
