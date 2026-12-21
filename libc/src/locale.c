// El locale, propio. Como en LLVM libc, sólo existe "C"; lo que cambia es que se respeta el
// contrato de POSIX y C23. Lo de LLVM libc 22.1.8 (src/locale/*.cpp) que se reemplaza:
//
// - setlocale(cat, NULL), la forma estándar de consultar el locale (C23 7.11.1.1), arma un
//   cpp::string_view con NULL, que llama a strlen(NULL): SIGSEGV. HarfBuzz la usa para el idioma
//   por defecto (hb_language_get_default). newlocale tiene el mismo string_view.
// - newlocale compara la máscara de categorías (LC_ALL_MASK = 0x7fffffff, LC_MESSAGES_MASK = 32)
//   con LC_ALL (6), que es una categoría: rechaza newlocale(LC_ALL_MASK, "C", 0) y devuelve 0.
// - uselocale devuelve el locale nuevo en vez del anterior, y el inicial es 0 en vez de
//   LC_GLOBAL_LOCALE: el modismo `old = uselocale(c); …; uselocale(old)` no restaura nada, y
//   uselocale(0) devuelve 0, que es el valor de error. Además es global, no por thread.

#include <locale.h>
#include <string.h>

static struct __locale_t c_locale_obj; // el único locale que existe
static thread_local locale_t current = LC_GLOBAL_LOCALE;

static bool is_c(const char *name) {
  return name[0] == '\0' || strcmp(name, "C") == 0 || strcmp(name, "POSIX") == 0;
}

char *setlocale(int category, const char *locale) {
  static char c_name[] = "C";
  if (category < LC_CTYPE || category > LC_ALL)
    return nullptr;
  if (locale == nullptr || is_c(locale))
    return c_name;
  return nullptr;
}

locale_t newlocale(int category_mask, const char *locale, locale_t base) {
  (void)base; // el único locale es estático: no hay nada que reusar ni liberar
  if ((category_mask & ~LC_ALL_MASK) != 0 || locale == nullptr || !is_c(locale))
    return (locale_t)0;
  return &c_locale_obj;
}

locale_t uselocale(locale_t newloc) {
  locale_t old = current;
  if (newloc != (locale_t)0)
    current = newloc;
  return old;
}

locale_t duplocale(locale_t loc) {
  (void)loc;
  return &c_locale_obj;
}

void freelocale(locale_t loc) {
  (void)loc; // estático
}
