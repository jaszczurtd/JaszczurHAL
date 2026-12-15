/* Usage: jh_compile_lock_test <shared|exclusive> <path> <waiting text>
 *        <command> [argument]...
 * Hold flock() of path (a lock file or a project directory) in the given
 * mode, run the command and release the lock once its output says
 * waiting text. Exit 0 when the command waited that way and then succeeded. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <unistd.h>

#define CHUNK 1024

int main(int argc, char **argv) {
  if (argc < 5 ||
      (strcmp(argv[1], "shared") != 0 && strcmp(argv[1], "exclusive") != 0))
    return 2;
  const char *waiting = argv[3];
  const size_t waiting_length = strlen(waiting);
  if (waiting_length == 0 || waiting_length >= CHUNK)
    return 2;
  const int lock = open(argv[2], O_RDONLY | O_CLOEXEC);
  const int mode = strcmp(argv[1], "shared") == 0 ? LOCK_SH : LOCK_EX;
  int output[2];
  if (lock < 0 || flock(lock, mode) != 0 || pipe(output) != 0)
    return 2;
  const pid_t child = fork();
  if (child < 0)
    return 2;
  if (child == 0) {
    /* A project clean reports its progress on stdout, a build on stderr. */
    close(output[0]);
    if (dup2(output[1], STDOUT_FILENO) < 0 ||
        dup2(output[1], STDERR_FILENO) < 0)
      _exit(126);
    close(output[1]);
    execv(argv[4], &argv[4]);
    _exit(127);
  }
  close(output[1]);
  char text[2 * CHUNK + 1];
  size_t partial = 0;
  bool observed = false, finish = false;
  while (!finish) {
    struct pollfd read_output = {.fd = output[0], .events = POLLIN};
    const int ready = poll(&read_output, 1, 20000);
    if (ready <= 0) {
      if (ready < 0 && errno == EINTR)
        continue;
      (void)kill(child, SIGINT);
      break;
    }
    const ssize_t length = read(output[0], text + partial, CHUNK);
    if (length <= 0) {
      if (length < 0 && errno == EINTR)
        continue;
      finish = length == 0;
      break;
    }
    (void)fwrite(text + partial, 1, (size_t)length, stderr);
    const size_t total = partial + (size_t)length;
    text[total] = '\0';
    if (!observed && strstr(text, waiting) != NULL) {
      observed = flock(lock, LOCK_UN) == 0;
      if (!observed)
        break;
    }
    /* Keep a tail that can start a split occurrence of waiting text. */
    partial = total < waiting_length ? total : waiting_length - 1;
    memmove(text, text + total - partial, partial);
  }
  close(output[0]);
  close(lock);
  int status = 0;
  pid_t waited;
  do {
    waited = waitpid(child, &status, 0);
  } while (waited < 0 && errno == EINTR);
  if (!observed)
    fprintf(stderr, "jh did not wait for the %s holder of %s\n", argv[1],
            argv[2]);
  return observed && finish && waited == child && WIFEXITED(status) &&
                 WEXITSTATUS(status) == 0
             ? 0
             : 1;
}
