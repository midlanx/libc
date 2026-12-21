// setlocale: la consulta con NULL (que en LLVM libc 22.1.8 da SIGSEGV), los nombres que
// existen y los que no, y que newlocale/uselocale sigan andando para HarfBuzz.
#include <locale.h>
#include <stdio.h>
#include <string.h>

#define CHECK(c)                                                                                   \
  do {                                                                                             \
    if (!(c)) {                                                                                    \
      printf("FALLA %s:%d: %s\n", __FILE__, __LINE__, #c);                                         \
      return 1;                                                                                    \
    }                                                                                              \
  } while (0)

int main(void) {
  for (int cat = LC_CTYPE; cat <= LC_ALL; cat++) {
    const char *q = setlocale(cat, nullptr);
    CHECK(q != nullptr && strcmp(q, "C") == 0);
  }
  CHECK(strcmp(setlocale(LC_ALL, "C"), "C") == 0);
  CHECK(strcmp(setlocale(LC_ALL, "POSIX"), "C") == 0);
  CHECK(strcmp(setlocale(LC_ALL, ""), "C") == 0);
  CHECK(setlocale(LC_ALL, "es_CO.UTF-8") == nullptr);
  CHECK(strcmp(setlocale(LC_CTYPE, nullptr), "C") == 0); // un nombre que no existe no cambia nada
  CHECK(setlocale(-1, nullptr) == nullptr);
  CHECK(setlocale(LC_ALL + 1, nullptr) == nullptr);
  CHECK(uselocale((locale_t)0) == LC_GLOBAL_LOCALE); // al arrancar, el global
  locale_t c = newlocale(LC_ALL_MASK, "C", (locale_t)0);
  CHECK(c != (locale_t)0);
  CHECK(newlocale(LC_MESSAGES_MASK, "POSIX", (locale_t)0) != (locale_t)0);
  CHECK(newlocale(LC_ALL_MASK, "es_CO.UTF-8", (locale_t)0) == (locale_t)0);
  CHECK(newlocale(LC_ALL_MASK, nullptr, (locale_t)0) == (locale_t)0);
  locale_t old = uselocale(c); // devuelve el anterior, no el nuevo
  CHECK(old == LC_GLOBAL_LOCALE);
  CHECK(uselocale((locale_t)0) == c);
  CHECK(uselocale(old) == c);
  CHECK(uselocale((locale_t)0) == LC_GLOBAL_LOCALE); // restaurado
  CHECK(duplocale(c) != (locale_t)0);
  freelocale(c);
  printf("locale: setlocale(cat, NULL) = \"C\" en las 7 categorías; C/POSIX/\"\" sí, otros no; "
         "newlocale con máscaras, uselocale devuelve el anterior\n");
  return 0;
}
