#include <stdio.h>
#include <stdlib.h>
#include <stdckdint.h>
#include <string.h>

int main(int argc, [[maybe_unused]] char **argv) {
  size_t n;
  bool ovf = ckd_mul(&n, (size_t)argc, sizeof(char *));
  char *copy = malloc(64);
  if (copy == nullptr || ovf) return 1;
  strcpy(copy, "MidlandUI sobre LLVM libc, sin glibc");
  printf("%s (argc=%d, %zu bytes)\n", copy, argc, n);
  free(copy);
  return 0;
}
