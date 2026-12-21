// random y srandom. LLVM libc 22.1.8 sólo trae rand/srand.
//
// Mismo generador que glibc TYPE_3 (r[i] = r[i-3] + r[i-31], semilla con LCG 16807): para una
// semilla dada produce la misma secuencia que glibc, que es lo que esperan los programas que
// fijan la semilla para reproducir resultados. NO es criptográfico.

#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>

enum { DEG = 31, SEP = 3, DISCARD = 310 };

static atomic_flag lock = ATOMIC_FLAG_INIT;
static int32_t state[DEG];
static int front = SEP;
static int rear = 0;
static bool seeded;

static void seed_unlocked(unsigned int seed) {
  if (seed == 0)
    seed = 1;
  state[0] = (int32_t)seed;
  int32_t word = (int32_t)seed;
  for (int i = 1; i < DEG; i++) {
    // word = (16807 * word) % 2147483647 sin desbordar (Schrage).
    int32_t hi = word / 127773;
    int32_t lo = word % 127773;
    word = 16807 * lo - 2836 * hi;
    if (word < 0)
      word += 2147483647;
    state[i] = word;
  }
  front = SEP;
  rear = 0;
  seeded = true;
}

static uint32_t next_unlocked(void) {
  uint32_t v = (uint32_t)state[front] + (uint32_t)state[rear];
  state[front] = (int32_t)v;
  front = (front + 1) % DEG;
  rear = (rear + 1) % DEG;
  return v >> 1;
}

void srandom(unsigned int seed) {
  while (atomic_flag_test_and_set_explicit(&lock, memory_order_acquire)) {
  }
  seed_unlocked(seed);
  for (int i = 0; i < DISCARD; i++)
    next_unlocked();
  atomic_flag_clear_explicit(&lock, memory_order_release);
}

long random(void) {
  if (!seeded)
    srandom(1);  // glibc: sin srandom previo, semilla 1
  while (atomic_flag_test_and_set_explicit(&lock, memory_order_acquire)) {
  }
  long r = (long)next_unlocked();
  atomic_flag_clear_explicit(&lock, memory_order_release);
  return r;
}
