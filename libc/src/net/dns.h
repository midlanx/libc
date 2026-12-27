// El cliente de DNS de getaddrinfo y getnameinfo. Ver dns.c.
#pragma once

#include <stddef.h>
#include <stdint.h>

enum { DNS_A = 1, DNS_CNAME = 5, DNS_PTR = 12, DNS_AAAA = 28 };
enum { DNS_NAME_MAX = 254 }; // 253 caracteres y el NUL

struct dns_answer {
  int type;                 // DNS_A, DNS_AAAA o DNS_PTR
  uint8_t addr[16];         // A y AAAA
  char name[DNS_NAME_MAX];  // PTR
};

enum { DNS_ANSWERS_MAX = 64 };
struct dns_result {
  int n;
  struct dns_answer answer[DNS_ANSWERS_MAX]; // lo que pase de 64 se descarta
  char canon[DNS_NAME_MAX];                  // el nombre al final de los CNAME
};

// Pregunta por `name` (como mucho dos tipos a la vez; 0 = ninguno). `search`: probar también con los dominios de
// búsqueda de resolv.conf. Devuelve 0 o un EAI_* de <netdb.h>.
int midland_dns_lookup(const char *name, const int types[2], bool search, struct dns_result *out);
