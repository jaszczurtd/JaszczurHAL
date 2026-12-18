/* Send Ctrl+C once the subprocess has published its PID. Leave stdout and
 * stderr attached to CTest so the caller can check the original diagnostics. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static pid_t read_pid(const char *path) {
  FILE *file = fopen(path, "r");
  if (!file)
    return 0;
  long value = 0;
  int fields = fscanf(file, "%ld", &value);
  fclose(file);
  return fields == 1 && value > 1 && value <= INT_MAX ? (pid_t)value : 0;
}

int main(int argc, char **argv) {
  if (argc < 4)
    return 2;
  const int group = strcmp(argv[1], "group") == 0;
  if (!group && strcmp(argv[1], "launcher") != 0)
    return 2;
  pid_t launcher = fork();
  if (launcher < 0)
    return 1;
  if (launcher == 0) {
    if (setsid() < 0)
      _exit(126);
    execv(argv[3], argv + 3);
    _exit(127);
  }

  const struct timespec delay = {0, 10000000};
  pid_t child = 0;
  int status = 0;
  for (int tick = 0; tick < 4000; ++tick) {
    pid_t finished = waitpid(launcher, &status, WNOHANG);
    if (finished == launcher) {
      if (!child || !WIFEXITED(status) || WEXITSTATUS(status) != 130) {
        fprintf(stderr, "Unexpected launcher status %d, child %ld\n", status,
                (long)child);
        return 1;
      }
      if (kill(child, 0) == 0 || errno != ESRCH) {
        fprintf(stderr, "Child %ld outlived its launcher\n", (long)child);
        return 1;
      }
      return 0;
    }
    if (finished < 0 && errno != EINTR)
      return 1;
    if (!child && (child = read_pid(argv[2])) != 0) {
      if (kill(group ? -launcher : launcher, SIGINT) < 0)
        break;
    }
    nanosleep(&delay, NULL);
  }
  fprintf(stderr, "Could not interrupt launcher, child %ld\n", (long)child);
  kill(-launcher, SIGKILL);
  kill(launcher, SIGKILL);
  while (waitpid(launcher, &status, 0) < 0 && errno == EINTR) {
  }
  return 1;
}
