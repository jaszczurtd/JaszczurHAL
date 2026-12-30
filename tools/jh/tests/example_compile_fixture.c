/* Stands in for jh compile under jh example build. Each call waits until two
 * examples have started, so a build with one worker fails. The example that
 * starts last takes longer: its result is missing when the build does not wait
 * for both workers. The variant of the example named by JH_TEST_FAIL_EXAMPLE
 * fails. */
#include "jh_esp_internal.h"
#include <jb/filesystem.h>
#include <jb/string.h>
#include <jb/thread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char calls[] = "example-calls";

static const char *option(int argc, char **argv, const char *name) {
  for (int i = 2; i + 1 < argc; ++i) {
    if (strcmp(argv[i], name) == 0)
      return argv[i + 1];
  }
  return NULL;
}

static hal_status_t count_entry(void *context, const char *name,
                                const jb_fs_info_t *info) {
  (void)name;
  (void)info;
  ++*(unsigned *)context;
  return HAL_OK;
}

static bool record(const char *example) {
  jb_string_t path = {0};
  const bool ok = jb_string_init(&path, jb_heap_allocator()) == HAL_OK &&
                  jb_string_append(&path, calls, strlen(calls)) == HAL_OK &&
                  jb_string_append(&path, "/", 1) == HAL_OK &&
                  jb_string_append(&path, example, strlen(example)) == HAL_OK &&
                  jb_fs_mkdir(jb_string_data(&path), true) == HAL_OK;
  jb_string_destroy(&path);
  return ok;
}

int main(int argc, char **argv) {
  const char *project = option(argc, argv, "--project");
  if (argc < 2 || strcmp(argv[1], "compile") != 0 || project == NULL)
    return 2;
  const char *example = esp_name(project);
  if (!record(example)) {
    printf("cannot record %s\n", example);
    return 3;
  }
  const uint64_t started = jb_monotonic_ms();
  bool waited = false;
  for (unsigned examples = 0;;) {
    if (jb_fs_list(calls, count_entry, &examples) != HAL_OK) {
      puts("cannot count the examples");
      return 3;
    }
    if (examples >= 2)
      break;
    if (jb_monotonic_ms() - started > 20000) {
      puts("no second example started");
      return 4;
    }
    examples = 0;
    waited = true;
    jb_sleep_ms(10);
  }
  if (!waited)
    jb_sleep_ms(300);
  const char *failing = getenv("JH_TEST_FAIL_EXAMPLE");
  if (failing != NULL && strcmp(failing, example) == 0 &&
      option(argc, argv, "--variant") != NULL) {
    printf("broken %s\n", example);
    return 1;
  }
  return 0;
}
