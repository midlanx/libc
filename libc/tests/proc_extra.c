// syscall, dprintf/vdprintf, sleep, clock_getres, sigismember, sigsuspend, pthread_kill,
// get/setsockopt, posix_fadvise y mount/umount sin privilegio (EPERM).

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond)                                                    \
  do {                                                                 \
    if (!(cond)) {                                                     \
      printf("FALLA %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
      return 1;                                                        \
    }                                                                  \
  } while (0)

#include <pthread.h>
#include <signal.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <syscall.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t got;
static void on_usr1(int) { got++; }

static pthread_t main_thread;
static void *killer(void *) {
  struct timespec ts = {.tv_sec = 0, .tv_nsec = 50'000'000L};
  nanosleep(&ts, nullptr);
  pthread_kill(main_thread, SIGUSR1);  // despierta a sigsuspend en el thread principal
  return nullptr;
}

static volatile pid_t worker_tid;
static volatile int worker_hits;
static pid_t hit_tid;
static void on_usr2(int) {
  hit_tid = (pid_t)syscall(SYS_gettid);
  worker_hits++;
}
static void *worker(void *) {
  worker_tid = (pid_t)syscall(SYS_gettid);
  while (!worker_hits) {
    struct timespec ts = {.tv_sec = 0, .tv_nsec = 1'000'000L};
    nanosleep(&ts, nullptr);
  }
  return nullptr;
}

static int vd(int fd, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int r = vdprintf(fd, fmt, ap);
  va_end(ap);
  return r;
}

int main(void) {
  // syscall(): igual a getpid(); error -> -1 y errno.
  CHECK(syscall(SYS_getpid) == getpid());
  errno = 0;
  CHECK(syscall(SYS_close, -1L) == -1 && errno == EBADF);
  CHECK(syscall(SYS_write, 1L, "", 0L) == 0);

  // dprintf a un pipe: corto, y largo (> 512 bytes, usa malloc).
  int p[2];
  CHECK(pipe(p) == 0);
  CHECK(dprintf(p[1], "hola %d %s", 42, "midland") == 15);
  char buf[16] = {};
  CHECK(read(p[0], buf, sizeof buf - 1) == 15 && strcmp(buf, "hola 42 midland") == 0);
  char longbuf[900];
  memset(longbuf, 'x', sizeof longbuf - 1);
  longbuf[sizeof longbuf - 1] = 0;
  CHECK(vd(p[1], "%s", longbuf) == 899);
  char back[1000];
  size_t total = 0;
  while (total < 899) {
    ssize_t r = read(p[0], back + total, sizeof back - total);
    CHECK(r > 0);
    total += (size_t)r;
  }
  CHECK(total == 899 && memcmp(back, longbuf, 899) == 0);
  close(p[0]);
  errno = 0;
  signal(SIGPIPE, SIG_IGN);
  CHECK(dprintf(p[1], "x") == -1 && errno == EPIPE);
  close(p[1]);

  // sleep(0) y clock_getres.
  CHECK(sleep(0) == 0);
  struct timespec res = {};
  CHECK(clock_getres(CLOCK_MONOTONIC, &res) == 0 && res.tv_sec == 0 && res.tv_nsec > 0);
  CHECK(clock_getres(CLOCK_REALTIME, nullptr) == 0);
  errno = 0;
  CHECK(clock_getres((clockid_t)9999, &res) == -1 && errno == EINVAL);

  // sigismember contra la máscara real del kernel.
  sigset_t s, cur;
  sigemptyset(&s);
  CHECK(sigismember(&s, SIGUSR1) == 0);
  sigaddset(&s, SIGUSR1);
  CHECK(sigismember(&s, SIGUSR1) == 1 && sigismember(&s, SIGUSR2) == 0);
  errno = 0;
  CHECK(sigismember(&s, 0) == -1 && errno == EINVAL);
  errno = 0;
  CHECK(sigismember(&s, 65) == -1 && errno == EINVAL);
  CHECK(sigprocmask(SIG_BLOCK, &s, nullptr) == 0);
  CHECK(sigprocmask(SIG_BLOCK, nullptr, &cur) == 0);
  CHECK(sigismember(&cur, SIGUSR1) == 1 && sigismember(&cur, SIGUSR2) == 0);

  // sigsuspend: SIGUSR1 bloqueada; un thread la manda con pthread_kill; sigsuspend la deja pasar.
  struct sigaction sa = {};
  sa.sa_handler = on_usr1;
  sigemptyset(&sa.sa_mask);
  CHECK(sigaction(SIGUSR1, &sa, nullptr) == 0);
  main_thread = pthread_self();
  pthread_t k;
  CHECK(pthread_create(&k, nullptr, killer, nullptr) == 0);
  sigset_t empty;
  sigemptyset(&empty);
  errno = 0;
  CHECK(sigsuspend(&empty) == -1 && errno == EINTR);
  CHECK(got == 1);
  pthread_join(k, nullptr);
  // sigsuspend restauró la máscara: SIGUSR1 sigue bloqueada.
  CHECK(sigprocmask(SIG_BLOCK, nullptr, &cur) == 0 && sigismember(&cur, SIGUSR1) == 1);

  // pthread_kill a OTRO thread: el handler tiene que correr en ese thread.
  sa.sa_handler = on_usr2;
  CHECK(sigaction(SIGUSR2, &sa, nullptr) == 0);
  pthread_t w;
  CHECK(pthread_create(&w, nullptr, worker, nullptr) == 0);
  while (worker_tid == 0) {
    struct timespec ts = {.tv_sec = 0, .tv_nsec = 1'000'000L};
    nanosleep(&ts, nullptr);
  }
  CHECK(pthread_kill(w, 0) == 0);
  CHECK(pthread_kill(w, SIGUSR2) == 0);
  CHECK(pthread_join(w, nullptr) == 0);
  CHECK(worker_hits == 1 && hit_tid == worker_tid);
  CHECK(pthread_kill(pthread_self(), 100) == EINVAL);

  // get/setsockopt sobre un socketpair. AF_UNIX da EPERM en el sandbox de Claude Code: SKIP.
  int sv[2];
  if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0) {
    if (errno == EPERM || errno == EACCES) {
      printf("SKIP: socketpair(AF_UNIX): %s (sandbox)\n", strerror(errno));
      return 77;
    }
    CHECK(!"socketpair");
  }
  int type = 0;
  socklen_t len = sizeof type;
  CHECK(getsockopt(sv[0], SOL_SOCKET, SO_TYPE, &type, &len) == 0 && type == SOCK_STREAM &&
        len == sizeof type);
  int size = 65536;
  CHECK(setsockopt(sv[0], SOL_SOCKET, SO_SNDBUF, &size, sizeof size) == 0);
  int got_size = 0;
  len = sizeof got_size;
  CHECK(getsockopt(sv[0], SOL_SOCKET, SO_SNDBUF, &got_size, &len) == 0 && got_size >= 65536);
  errno = 0;
  CHECK(getsockopt(-1, SOL_SOCKET, SO_TYPE, &type, &len) == -1 && errno == EBADF);
  close(sv[0]);
  close(sv[1]);

  // posix_fadvise sobre un archivo; error devuelto como código, no por errno.
  char path[512];
  const char *tmp = getenv("TMPDIR");
  snprintf(path, sizeof path, "%s/midland-fadv-XXXXXX", tmp ? tmp : "/tmp");
  int fd = mkstemp(path);
  CHECK(fd >= 0);
  unlink(path);
  CHECK(write(fd, "datos", 5) == 5);
  CHECK(posix_fadvise(fd, 0, 0, POSIX_FADV_SEQUENTIAL) == 0);
  CHECK(posix_fadvise(fd, 0, 5, POSIX_FADV_DONTNEED) == 0);
  errno = 0;
  CHECK(posix_fadvise(fd, 0, 0, 99) == EINVAL && errno == 0);
  close(fd);
  CHECK(posix_fadvise(-1, 0, 0, POSIX_FADV_NORMAL) == EBADF);

  // mount/umount sin privilegio: EPERM (no se monta nada). Como root podría dar otro error, y
  // entonces el test no prueba nada: SKIP.
  if (geteuid() == 0) {
    puts("SKIP: corriendo como root, mount no daría EPERM");
    return 77;
  }
  errno = 0;
  CHECK(mount("none", "/tmp", "tmpfs", MS_RDONLY, nullptr) == -1 && errno == EPERM);
  errno = 0;
  CHECK(umount2("/", MNT_DETACH) == -1 && errno == EPERM);
  errno = 0;
  CHECK(umount("/") == -1 && errno == EPERM);
  puts("ok");
  return 0;
}
