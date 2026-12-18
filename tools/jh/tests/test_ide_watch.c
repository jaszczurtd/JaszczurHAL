/* Drive --watch with a deterministic save during resolution, followed by
 * edits of the malformed root and then of a binding alone. With the
 * arguments configure-debug <host environment> <settings>, save the settings
 * while configure-debug asks for confirmation instead. */
#include "jh_cli_internal.h"
#include "jh_hardware.h"
#include "jh_monitor.h"
#include "jh_process_support.h"
#include <jb/filesystem.h>
#include <string.h>

static unsigned resolutions, pauses;
static bool failed;
static jb_file_data_t tree, binding;
static const char *settings;
static const char saved[] = "{\"editor.tabSize\": 3}\n";

static void save(const char *file, const jb_file_data_t *original) {
  bool changed = false;
  const void *data = original ? (const void *)original->data : "{";
  if (jb_file_write_atomic(file, data, original ? original->length : 1, false,
                           &changed) != HAL_OK ||
      !changed)
    failed = true;
}

hal_status_t jh_test_resolve(jh_hardware_t *hw, const char *target,
                             const char *assembly, jh_failure_t *failure) {
  const hal_status_t result =
      jh_hardware_resolve(hw, target, assembly, failure);
  if (++resolutions == 1)
    save("device_tree.json", NULL);
  return result;
}

void jh_test_pause(const jh_monitor_host_t *host, uint32_t ms) {
  (void)host;
  if (ms != 500)
    failed = true;
  switch (++pauses) {
  case 1:
    save("device_tree.json", &tree);
    break;
  case 2:
    save("bindings/extra.json", NULL);
    break;
  case 3:
    save("bindings/extra.json", &binding);
    break;
  }
}

bool jh_test_confirm(jh_cli_t *ctx, const char *prompt) {
  (void)ctx;
  (void)prompt;
  bool changed = false;
  if (settings == NULL ||
      jb_file_write_atomic(settings, saved, strlen(saved), false, &changed) !=
          HAL_OK ||
      !changed)
    failed = true;
  return true;
}

bool jh_cli_install_cancellation(jh_cli_t *ctx) {
  (void)ctx;
  return true;
}

bool jh_cli_canceled(void *user) {
  (void)user;
  return failed || pauses >= 4 || resolutions > 4;
}

static bool locate(const char *text, const char *pointer, size_t line,
                   size_t column) {
  bool changed;
  if (jb_file_write_atomic("locate.json", text, strlen(text), false,
                           &changed) != HAL_OK)
    return false;
  jh_failure_t error;
  jh_failure_init(&error);
  (void)jh_fail_pointer(&error, "TEST", jh_span("locate.json"),
                        jh_span(pointer), JH_PARTS(jh_span("test")));
  jh_hardware_locate(&error, 4096);
  const bool ok = error.line == line && error.column == column;
  if (!ok)
    fprintf(stderr, "pointer '%s': expected %zu:%zu, got %zu:%zu\n", pointer,
            line, column, error.line, error.column);
  jh_failure_destroy(&error);
  return ok;
}

/* A save between the read of the settings and their replacement wins:
 * configure-debug fails and writes neither the settings nor a backup. */
static int configure_race(const char *record, const char *path) {
  jh_cli_t ctx = {0};
  jh_failure_init(&ctx.failure);
  jh_json_location_init(&ctx.location);
  jb_string_t cwd = {0}, root = {0};
  jb_file_data_t kept = {0};
  jb_fs_info_t info;
  bool found = false;
  bool ok =
      jb_string_init(&root, jb_heap_allocator()) == HAL_OK &&
      jb_string_init(&cwd, jb_heap_allocator()) == HAL_OK &&
      jb_string_init(&ctx.result, jb_heap_allocator()) == HAL_OK &&
      jb_vector_init(&ctx.workspace, 1, jb_heap_allocator()) == HAL_OK &&
      jh_list_init(&ctx.strings) == HAL_OK &&
      jh_working_directory(&cwd, &ctx.failure) == HAL_OK &&
      jh_process_environment("JH_TEST_IDE_ROOT", &root, &found) == HAL_OK &&
      found;
  const char *backup =
      ok ? jh_cli_text(&ctx,
                       JH_PARTS(jh_span(path), jh_span(".jaszczurhal.bak")))
         : "";
  if (ok) {
    settings = path;
    ctx.base = jb_string_data(&cwd);
    ctx.args.present[opt_root] = ctx.args.present[opt_settings] = true;
    ctx.args.present[opt_host_environment] = true;
    ctx.args.values[opt_root] = jb_string_data(&root);
    ctx.args.values[opt_host_environment] = record;
    ctx.args.values[opt_settings] = path;
    ok = jh_cli_ide_configure_debug(&ctx) == 0 && ctx.failure.exit_code == 1 &&
         !failed && jb_file_read(path, 4096, &kept) == HAL_OK &&
         kept.length == strlen(saved) &&
         memcmp(kept.data, saved, kept.length) == 0 &&
         jb_fs_status(backup, false, &info) == HAL_ENOENT;
  }
  if (!ok)
    fprintf(stderr, "configure-debug race failed: %s\n",
            jb_string_data(&ctx.failure.message));
  jb_file_release(&kept);
  jb_string_destroy(&root);
  jb_string_destroy(&cwd);
  jb_string_destroy(&ctx.result);
  jb_vector_destroy(&ctx.workspace);
  jh_list_destroy(&ctx.strings);
  jh_json_location_destroy(&ctx.location);
  jh_failure_destroy(&ctx.failure);
  return ok ? 0 : 1;
}

int main(int argc, char **argv) {
  if (argc == 4 && strcmp(argv[1], "configure-debug") == 0)
    return configure_race(argv[2], argv[3]);
  const char *text =
      "{\r\n  \"a/b\": [1, {\"c~d\": true}],\r\n  \"e\": {}\r\n}";
  if (!locate(text, "/a~1b", 2, 3) || !locate(text, "/a~1b/1/c~0d", 2, 15) ||
      !locate(text, "/a~1b/0", 2, 11) || !locate(text, "/e/missing", 3, 3) ||
      !locate(text, "", 1, 1) || !locate("{", "/a", 1, 1) ||
      !locate("{\"Ł\":1,\"x\":0}", "/x", 1, 8))
    return 1;
  jh_cli_t ctx = {0};
  jh_failure_init(&ctx.failure);
  jb_string_t cwd = {0}, root = {0};
  bool found = false;
  bool ok =
      jb_string_init(&root, jb_heap_allocator()) == HAL_OK &&
      jb_string_init(&cwd, jb_heap_allocator()) == HAL_OK &&
      jh_working_directory(&cwd, &ctx.failure) == HAL_OK &&
      jh_process_environment("JH_TEST_IDE_ROOT", &root, &found) == HAL_OK &&
      found && jh_list_init(&ctx.strings) == HAL_OK &&
      jb_file_read("device_tree.json", 65536, &tree) == HAL_OK &&
      jb_file_read("bindings/extra.json", 65536, &binding) == HAL_OK;
  if (ok) {
    ctx.base = jb_string_data(&cwd);
    ctx.args.present[opt_root] = ctx.args.present[opt_project] = true;
    ctx.args.present[opt_watch] = true;
    ctx.args.values[opt_root] = jb_string_data(&root);
    ctx.args.values[opt_project] = ".";
    ok = jh_cli_ide_check_hardware(&ctx) == 1 && ctx.failure.status == HAL_OK &&
         !failed && pauses == 4 && resolutions == 4;
  }
  if (!ok)
    fprintf(stderr, "watch failed after %u pauses, %u resolutions: %s\n",
            pauses, resolutions, jb_string_data(&ctx.failure.message));
  jb_file_release(&tree);
  jb_file_release(&binding);
  jb_string_destroy(&root);
  jb_string_destroy(&cwd);
  jh_list_destroy(&ctx.strings);
  jh_failure_destroy(&ctx.failure);
  return ok ? 0 : 1;
}
