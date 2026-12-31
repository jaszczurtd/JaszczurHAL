/* Reuse a plan after copying, skipping copies, and a failed pair. */
#include "jh_compile.h"
#include "jh_json_file.h"
#include "jh_process_support.h"
#include "jh_test_uf2.h"
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <wchar.h>
#include <windows.h>
#endif

int main(int argc, char **argv) {
  if (argc == 4 && !strcmp(argv[1], "--uf2"))
    return write_test_uf2(argv[2],
                          !strcmp(argv[3], "rp2350") ? 0xe48bff59 : 0xe48bff56,
                          argv[3])
               ? 0
               : 1;
  /* check_compile.cmake also puts this executable on PATH as py.exe. */
  if (argc > 1) {
#ifdef _WIN32
    /* The Python 3.13 launcher reads the raw selector before argv parsing. */
    if (wcsstr(GetCommandLineW(), L"\"-3\"") != NULL)
      return 2;
#endif
    jb_string_t python = {0};
    bool found = false;
    const bool ok =
        argc == 4 && strcmp(argv[1], "-3") == 0 && strcmp(argv[2], "-c") == 0 &&
        jb_string_init(&python, jb_heap_allocator()) == HAL_OK &&
        jh_process_environment("JH_TEST_PY_LAUNCHER", &python, &found) ==
            HAL_OK &&
        found && fputs(jb_string_data(&python), stdout) >= 0;
    jb_string_destroy(&python);
    return ok ? 0 : 1;
  }
  jh_failure_t error;
  jh_failure_init(&error);
  jh_compile_t plan;
  jh_compile_init(&plan);
  jb_string_t base = {0}, root = {0}, program = {0};
  bool found = false;
  bool ok =
      jb_string_init(&base, jb_heap_allocator()) == HAL_OK &&
      jb_string_init(&root, jb_heap_allocator()) == HAL_OK &&
      jb_string_init(&program, jb_heap_allocator()) == HAL_OK &&
      jh_working_directory(&base, &error) == HAL_OK &&
      jh_process_environment("JH_EXECUTABLE_ROOT", &root, &found) == HAL_OK &&
      found &&
      jh_process_environment("JH_EXECUTABLE", &program, &found) == HAL_OK &&
      found;
  jh_compile_options_t options = {.root = jb_string_data(&root),
                                  .base = jb_string_data(&base),
                                  .project = ".",
                                  .target = "",
                                  .board = "",
                                  .assembly = "",
                                  .variant = "",
                                  .port = "",
                                  .bootsel_volume = "",
                                  .python = "",
                                  .jh = jb_string_data(&program),
                                  .log = stderr};
  if (ok)
    ok = jh_compile_plan(&options, &plan, &error) == HAL_OK;
  for (size_t i = 0; ok && i < 3; ++i) {
    const bool copy = i != 2;
    options.uf2_copy = copy ? "api-copies" : NULL;
    options.ota_copy = options.uf2_copy;
    ok = jh_compile_build(&options, &plan, &error) == HAL_OK &&
         (plan.uf2 != NULL) == copy && (plan.ota != NULL) == copy;
  }
  if (ok) {
    options.uf2_copy = "api-copies";
    options.ota_copy = "api-copies/blocked";
    ok = jh_compile_build(&options, &plan, &error) != HAL_OK &&
         error.exit_code == 5 && plan.uf2 == NULL && plan.ota == NULL;
  }
  if (ok) {
    jh_failure_destroy(&error);
    jh_failure_init(&error);
    options.ota_copy = options.uf2_copy;
    ok = jh_compile_build(&options, &plan, &error) == HAL_OK &&
         plan.uf2 != NULL && plan.ota != NULL;
  }
  if (!ok)
    fprintf(stderr, "repeated build copy result: %s\n",
            jb_string_data(&error.message));
  jh_compile_destroy(&plan);
  jh_failure_destroy(&error);
  jb_string_destroy(&program);
  jb_string_destroy(&root);
  jb_string_destroy(&base);
  return ok ? 0 : 1;
}
