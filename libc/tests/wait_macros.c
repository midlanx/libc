// WIFEXITED, WIFSIGNALED, WIFSTOPPED y WIFCONTINUED contra el contrato POSIX: con estados armados a
// mano (incluido el de PTRACE_EVENT_STOP que encontró Plataforma) y con un hijo real parado y
// después matado. Antes del overlay libc/include/sys/wait.h, WIFSIGNALED daba verdadero para un
// proceso parado.

#include <signal.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>

static int failures;
static void check(const char *what, int status, int exited, int signaled, int stopped) {
  int e = WIFEXITED(status) != 0, s = WIFSIGNALED(status) != 0, t = WIFSTOPPED(status) != 0;
  if (e != exited || s != signaled || t != stopped) {
    printf("FALLA %-28s 0x%06x: exited %d signaled %d stopped %d (esperado %d %d %d)\n", what,
           status, e, s, t, exited, signaled, stopped);
    failures++;
  }
}

int main(void) {
  check("exit(0)", 0x0000, 1, 0, 0);
  check("exit(1)", 0x0100, 1, 0, 0);
  check("SIGKILL", 0x0009, 0, 1, 0);
  check("SIGSEGV con core", 0x008b, 0, 1, 0);
  check("parado por SIGSTOP", 0x137f, 0, 0, 1);
  check("PTRACE_EVENT_STOP", 0x80057f, 0, 0, 1);
  check("continuado (SIGCONT)", 0xffff, 0, 0, 0);
  if (!WIFCONTINUED(0xffff) || WIFCONTINUED(0x137f) || WIFCONTINUED(0)) {
    printf("FALLA: WIFCONTINUED\n");
    failures++;
  }

  pid_t pid = fork();
  if (pid < 0) {
    printf("SKIP: fork falló\n");
    return 77;
  }
  if (pid == 0) {
    raise(SIGSTOP);
    _exit(3);
  }
  int st = 0;
  if (waitpid(pid, &st, WUNTRACED) != pid) {
    printf("FALLA: waitpid WUNTRACED\n");
    return 1;
  }
  check("hijo real parado", st, 0, 0, 1);
  if (WIFSTOPPED(st) && WSTOPSIG(st) != SIGSTOP) {
    printf("FALLA: WSTOPSIG %d\n", WSTOPSIG(st));
    failures++;
  }
  kill(pid, SIGKILL);
  waitpid(pid, &st, 0);
  check("hijo real matado", st, 0, 1, 0);
  if (WIFSIGNALED(st) && WTERMSIG(st) != SIGKILL) {
    printf("FALLA: WTERMSIG %d\n", WTERMSIG(st));
    failures++;
  }
  printf(failures ? "%d fallas\n" : "OK\n", failures);
  return failures != 0;
}
