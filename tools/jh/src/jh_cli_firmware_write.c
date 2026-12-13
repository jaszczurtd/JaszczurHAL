#include "jh_build_metadata.h"
#include "jh_cli_internal.h"
#include "jh_compile.h"
#include "jh_firmware_internal.h"
#include "jh_json_digest.h"
#include "jh_process_support.h"
#include <ctype.h>
#include <inttypes.h>
#include <jb/filesystem.h>
#include <limits.h>
#include <string.h>

enum { RP_ERASE_SECTOR = 4096 };

typedef struct {
  const char *file;
  uint64_t address, capacity, tail;
  bool reboot;
} data_image_t;

typedef struct {
  const char *load[12], *verify[11], *reboot[4];
} data_commands_t;

static bool read_object(jh_cli_t *ctx, const char *path, jb_json_tree_t **tree,
                        jb_json_tree_view_t *object) {
  return ctx->failure.status == HAL_OK &&
         jh_cli_ok(ctx, jh_json_read_value(&ctx->location, path,
                                           JH_FIRMWARE_METADATA_BYTES, tree,
                                           &ctx->failure)) &&
         jh_cli_ok(ctx, jb_json_tree_root(*tree, object)) &&
         jh_cli_require(
             ctx, jh_json_type(*object) == JB_JSON_OBJECT ? HAL_OK : HAL_ETYPE,
             2, "flash data configuration must be a JSON object");
}

static const char *object_text(jh_cli_t *ctx, jb_json_tree_view_t object,
                               const char *name) {
  const jb_json_tree_view_t field = jh_json_field(object, name);
  if (field.tree == NULL)
    return "";
  jb_json_span_t text = {0};
  if (!jh_cli_require(ctx,
                      jh_json_string(field, &text) &&
                              memchr(text.data, '\0', text.length) == NULL
                          ? HAL_OK
                          : HAL_ECONFIG,
                      2, "invalid flash data configuration string"))
    return "";
  return jh_cli_text(ctx, JH_PARTS(text));
}

static const char *selected_assembly(jh_cli_t *ctx, const char *project) {
  const char *const files[] = {".vscode/jaszczurhal.local.json",
                               ".vscode/jaszczurhal.project.json"};
  for (size_t i = 0; i < COUNTOF(files) && ctx->failure.status == HAL_OK; ++i) {
    const char *path = jh_cli_path(ctx, files[i], project, false);
    jb_json_tree_t *tree = NULL;
    jb_json_tree_view_t object = {0};
    bool exists = false;
    const char *assembly = "";
    if (ctx->failure.status == HAL_OK &&
        jh_cli_ok(ctx, jh_json_read_settings(&ctx->location, path,
                                             JH_FIRMWARE_METADATA_BYTES, &tree,
                                             &exists, &ctx->failure)) &&
        exists && jh_cli_ok(ctx, jb_json_tree_root(tree, &object)))
      assembly = object_text(ctx, object, "assembly");
    jb_json_tree_destroy(tree);
    if (*assembly)
      return assembly;
  }
  return "";
}

static uint64_t number(jh_cli_t *ctx, jb_json_span_t value, const char *name,
                       const char *source) {
  uint64_t result = 0;
  if (!jh_metadata_unsigned(value, &result) &&
      (source == NULL || jh_cli_source(ctx, source)))
    (void)jh_cli_error(ctx, HAL_EINVAL, 2,
                       JH_PARTS(jh_span("invalid flash data "), jh_span(name)));
  return result;
}

static uint64_t object_number(jh_cli_t *ctx, jb_json_tree_view_t object,
                              const char *name) {
  jb_json_span_t text = {0};
  (void)jb_json_tree_text(jh_json_field(object, name), &text);
  return number(ctx, text, name, NULL);
}

static const char *environment(jh_cli_t *ctx, const char *name) {
  if (name == NULL || !*name || ctx->failure.status != HAL_OK)
    return "";
  jb_string_t text = {0};
  bool found = false;
  const char *value = "";
  if (jh_cli_ok(ctx, jb_string_init(&text, jb_heap_allocator())) &&
      jh_cli_ok(ctx, jh_process_environment(name, &text, &found)) && found)
    value = jh_cli_text(ctx, JH_PARTS(jh_string_span(&text)));
  jb_string_destroy(&text);
  return value;
}

static bool reboot_setting(const char *value) {
  char text[6] = {0};
  while (isspace((unsigned char)*value))
    ++value;
  size_t length = strlen(value);
  while (length && isspace((unsigned char)value[length - 1]))
    --length;
  if (length >= sizeof text)
    return true;
  for (size_t i = 0; i < length; ++i)
    text[i] = (char)tolower((unsigned char)value[i]);
  return strcmp(text, "0") && strcmp(text, "false") && strcmp(text, "no") &&
         strcmp(text, "off");
}

static bool data_image(jh_cli_t *ctx, jb_json_tree_view_t profile,
                       const char *project, data_image_t *image) {
  const jh_arguments_t *a = &ctx->args;
  const bool explicit_address = a->present[opt_address];
  const char *address_source =
      explicit_address ? "--address" : object_text(ctx, profile, "addressEnv");
  const char *address = explicit_address ? a->values[opt_address]
                                         : environment(ctx, address_source);
  image->address =
      *address || explicit_address
          ? number(ctx, jh_span(address), "address", address_source)
          : object_number(ctx, profile, "address");
  image->capacity = a->present[opt_flash_size]
                        ? number(ctx, jh_span(a->values[opt_flash_size]),
                                 "flash size", "--flash-size")
                        : object_number(ctx, profile, "flashSize");
  const uint64_t minimum = object_number(ctx, profile, "reservedTailSize");
  image->tail = a->present[opt_reserved_tail_size]
                    ? number(ctx, jh_span(a->values[opt_reserved_tail_size]),
                             "reserved tail size", "--reserved-tail-size")
                    : minimum;
  image->reboot = a->present[opt_reboot] ||
                  (!a->present[opt_no_reboot] &&
                   reboot_setting(environment(
                       ctx, object_text(ctx, profile, "rebootEnv"))));
  if (image->tail < minimum) {
    (void)jh_cli_source(ctx, "--reserved-tail-size");
    return jh_cli_require(
        ctx, HAL_EINVAL, 2,
        "reserved tail size cannot be smaller than the build configuration");
  }
  const char *file = jb_vector_size(&a->command) == 3
                         ? jb_string_data(jh_list_at(&a->command, 2))
                         : a->values[opt_file];
  if (*file) {
    if (!jh_cli_source(ctx, file))
      return false;
    image->file = jh_cli_path(ctx, file, ctx->base, true);
  } else {
    image->file =
        jh_cli_path(ctx, object_text(ctx, profile, "file"), project, true);
  }
  return ctx->failure.status == HAL_OK;
}

static bool check_range(jh_cli_t *ctx, const jh_firmware_plan_t *plan,
                        const data_image_t *image, size_t length) {
  if (!jh_cli_require(ctx,
                      image->capacity > 0 && image->capacity <= plan->size &&
                              image->tail <= image->capacity
                          ? HAL_OK
                          : HAL_EINVAL,
                      2,
                      "flash size or reserved tail exceeds the build layout") ||
      !jh_cli_require(ctx,
                      length != 0 && image->address <= UINT32_MAX &&
                              image->address >= plan->address &&
                              image->address + length <=
                                  (uint64_t)plan->address + image->capacity
                          ? HAL_OK
                          : HAL_EINVAL,
                      2, "payload is empty or beyond the flash range"))
    return false;
  const uint64_t mask = RP_ERASE_SECTOR - 1;
  const uint64_t erase_begin = image->address & ~mask;
  const uint64_t erase_end = (image->address + length + mask) & ~mask;
  const uint64_t tail = (uint64_t)plan->address + image->capacity - image->tail;
  return jh_cli_require(ctx,
                        erase_begin >= plan->image_end &&
                                erase_begin >= plan->program.begin
                            ? HAL_OK
                            : HAL_EINVAL,
                        2, "payload erase range overlaps the firmware image") &&
         jh_cli_require(ctx,
                        erase_end <= tail && erase_end <= plan->program.end
                            ? HAL_OK
                            : HAL_EINVAL,
                        2,
                        "payload erase range overlaps the reserved tail or "
                        "leaves the program region");
}

static const char *managed_tool(jh_cli_t *ctx, const char *file,
                                jh_json_location_t *location,
                                jh_failure_t *failure) {
  jb_json_tree_t *tree = NULL;
  jb_json_tree_view_t root = {0};
  const char *tool = "";
  const hal_status_t status = jh_json_read_value(
      location, file, JH_FIRMWARE_METADATA_BYTES, &tree, failure);
  if (status == HAL_OK) {
    jb_json_span_t name = {0};
    if (jb_json_tree_root(tree, &root) == HAL_OK &&
        jh_json_string(jh_json_field(jh_json_field(root, "tools"), "picotool"),
                       &name) &&
        name.length != 0 && memchr(name.data, '\0', name.length) == NULL)
      tool = jh_cli_text(ctx, JH_PARTS(name));
    else
      (void)jh_fail(failure, HAL_ECONFIG, 2,
                    JH_PARTS(jh_span("missing or invalid tools.picotool in "),
                             jh_span(file)));
  } else if (failure == &ctx->failure && !location->located &&
             jb_string_size(&failure->message) != 0) {
    (void)jh_fail(failure, status, failure->exit_code,
                  JH_PARTS(jh_string_span(&failure->message), jh_span(": "),
                           jh_span(file)));
  }
  jb_json_tree_destroy(tree);
  return tool;
}

static const char *optional_managed_tool(jh_cli_t *ctx, const char *file) {
  if (!*file || ctx->failure.status != HAL_OK)
    return "";
  jh_json_location_t location;
  jh_json_location_init(&location);
  jh_failure_t failure;
  jh_failure_init(&failure);
  const char *tool = managed_tool(ctx, file, &location, &failure);
  if (failure.status == HAL_ENOMEM)
    (void)jh_cli_ok(ctx, failure.status);
  jh_failure_destroy(&failure);
  jh_json_location_destroy(&location);
  return tool;
}

static const char *resolve_tool(jh_cli_t *ctx, const char *name,
                                jh_failure_t *failure) {
  jb_string_t resolved = {0};
  const char *tool = "";
  if (jh_cli_ok(ctx, jb_string_init(&resolved, jb_heap_allocator())) &&
      jh_process_executable(name, ctx->base, false, &resolved, failure) ==
          HAL_OK &&
      jh_process_check_executable(jb_string_data(&resolved), failure) == HAL_OK)
    tool = jh_cli_text(ctx, JH_PARTS(jh_string_span(&resolved)));
  jb_string_destroy(&resolved);
  return tool;
}

static const char *explicit_picotool(jh_cli_t *ctx) {
  const jh_arguments_t *a = &ctx->args;
  const char *tool = "";
  if (a->present[opt_host_environment]) {
    if (!jh_cli_source(ctx, "--host-environment") ||
        !jh_cli_value(ctx, opt_host_environment,
                      "--host-environment requires a file"))
      return "";
    const char *file =
        jh_cli_path(ctx, a->values[opt_host_environment], ctx->base, false);
    if (ctx->failure.status != HAL_OK)
      return "";
    const char *name = managed_tool(ctx, file, &ctx->location, &ctx->failure);
    if (ctx->failure.status != HAL_OK)
      return "";
    tool = resolve_tool(ctx, name, &ctx->failure);
  }
  if (a->present[opt_tool]) {
    const char *name = a->values[opt_tool];
    if (jh_cli_source(ctx, *name ? name : "--tool") &&
        jh_cli_value(ctx, opt_tool, "--tool requires a picotool executable"))
      tool = resolve_tool(ctx, name, &ctx->failure);
  }
  return tool;
}

static const char *picotool(jh_cli_t *ctx, const char *root,
                            const char *build_tool) {
  if (ctx->args.present[opt_tool] || ctx->args.present[opt_host_environment])
    return explicit_picotool(ctx);
  if (!jh_cli_source(ctx, "picotool"))
    return "";
  const char *windows =
      jh_cli_path(ctx, ".build/windows/host-environment.json", root, false);
  const char *names[] = {
      environment(ctx, "JH_PICOTOOL_EXECUTABLE"),
      environment(ctx, "PICOTOOL"),
      optional_managed_tool(ctx, environment(ctx, "JH_HOST_ENVIRONMENT")),
      optional_managed_tool(ctx, windows),
      build_tool,
      jh_cli_path(ctx,
                  ".build/tools/picotool/picotool"
#ifdef _WIN32
                  ".exe"
#endif
                  ,
                  root, false),
      "picotool",
      "picotool.exe"};
  const char *found = "";
  for (size_t i = 0; i < COUNTOF(names) && ctx->failure.status == HAL_OK; ++i) {
    if (names[i] == NULL || !*names[i])
      continue;
    jh_failure_t lookup;
    jh_failure_init(&lookup);
    found = resolve_tool(ctx, names[i], &lookup);
    if (lookup.status == HAL_ENOMEM)
      (void)jh_cli_ok(ctx, lookup.status);
    jh_failure_destroy(&lookup);
    if (*found)
      break;
  }
  (void)jh_cli_require(
      ctx, *found ? HAL_OK : HAL_ENOENT, 2,
      "picotool was not found; run JaszczurHAL setup or pass --tool");
  return found;
}

static data_commands_t commands(const char *file, const char *address,
                                const char *serial) {
  const char *select = serial && *serial ? "--ser" : NULL;
  return (data_commands_t){.load = {"load", "--ignore-partitions", "-v", file,
                                    "-t", "bin", "-o", address, select, serial,
                                    NULL},
                           .verify = {"verify", file, "-t", "bin", "-o",
                                      address, select, serial, NULL},
                           .reboot = {"reboot", select, serial, NULL}};
}

static hal_status_t tool_log(void *context, jb_process_stream_t stream,
                             const unsigned char *data, size_t length) {
  const jh_cli_t *ctx = context;
  FILE *output = ctx->json || stream == JB_PROCESS_STDERR ? stderr : stdout;
  return fwrite(data, 1, length, output) == length ? HAL_OK : HAL_EIO;
}

static bool run(jh_cli_t *ctx, const char *tool, const char *const *arguments,
                uint32_t timeout, const char *device_state) {
  if (!jh_cli_source(ctx, tool))
    return false;
  const jb_process_options_t process = {
      tool,    arguments, ctx->base,       NULL,
      timeout, tool_log,  jh_cli_canceled, ctx};
  const hal_status_t status = jb_process_run(&process, &ctx->process);
  ctx->process_attempted = ctx->process.started;
  if (device_state != NULL && ctx->process.started)
    ctx->device_state = "unknown";
  if (status != HAL_OK)
    return jh_cli_error(
        ctx, status, status == HAL_ECANCELED ? 130 : 3,
        JH_PARTS(jh_span("could not run picotool "), jh_span(arguments[0])));
  const uint32_t exit_code = ctx->process.exit_code;
  if (!ctx->process.exited || ctx->process.term_signal || exit_code != 0)
    return jh_cli_error(ctx, HAL_EIO,
                        exit_code > 0 && exit_code <= INT_MAX ? (int)exit_code
                                                              : 3,
                        JH_PARTS(jh_span("picotool "), jh_span(arguments[0]),
                                 jh_span(" failed")));
  if (device_state != NULL)
    ctx->device_state = device_state;
  return true;
}

static void result(jh_cli_t *ctx, const data_image_t *image, const char *tool,
                   const char *address, const char *digest, size_t length,
                   const data_commands_t *command, bool dry_run) {
  if (!ctx->json)
    (void)fprintf(stdout,
                  "picotool: %s\npayload:  %s (%zu bytes, SHA-256 %s)\n"
                  "address:  %s\nreserved: %" PRIu64
                  " bytes at the flash tail\n",
                  tool, image->file, length, digest, address, image->tail);
  if (ctx->json || dry_run) {
    jh_result_begin(ctx, 10 * jh_cli_list_bytes(&ctx->strings) + 4096, 32);
    jh_result_text(ctx, "command", "firmware.write");
    jh_result_text(ctx, "status", "HAL_OK");
    jh_result_text(ctx, "file", image->file);
    jh_result_number(ctx, "size", length);
    jh_result_number(ctx, "address", (size_t)image->address);
    jh_result_number(ctx, "reservedTailSize", (size_t)image->tail);
    jh_result_text(ctx, "sha256", digest);
    jh_result_boolean(ctx, "dryRun", dry_run);
    jh_result_text(ctx, "deviceState",
                   ctx->device_state ? ctx->device_state : "unchanged");
    if (dry_run) {
      jh_result_array(ctx, "commands");
      const char *const *steps[] = {command->load, command->verify,
                                    image->reboot ? command->reboot : NULL};
      for (size_t i = 0; i < COUNTOF(steps) && steps[i]; ++i) {
        jh_result_array(ctx, NULL);
        jh_result_item(ctx, jh_span(tool));
        for (size_t j = 0; steps[i][j]; ++j)
          jh_result_item(ctx, jh_span(steps[i][j]));
        jh_result_array_end(ctx);
      }
      jh_result_array_end(ctx);
    }
    (void)jh_result_finish(ctx);
  }
  if (!ctx->json)
    (void)fprintf(stdout, "%s\n",
                  dry_run ? "Dry run completed; USB was not accessed."
                          : "Data uploaded and verified.");
}

int jh_cli_firmware_write(jh_cli_t *ctx) {
  if (!jh_cli_value(ctx, opt_project, "firmware write requires --project") ||
      !jh_cli_value(ctx, opt_root, "firmware write requires --root"))
    return 0;
  const jh_arguments_t *a = &ctx->args;
  if (!jh_cli_require(ctx,
                      jb_vector_size(&a->command) == 3 && a->present[opt_file]
                          ? HAL_EINVAL
                          : HAL_OK,
                      2, "give one data file as an argument or with --file") ||
      !jh_cli_require(ctx,
                      a->present[opt_reboot] && a->present[opt_no_reboot]
                          ? HAL_EINVAL
                          : HAL_OK,
                      2, "choose --reboot or --no-reboot"))
    return 0;
  const char *root = jh_cli_checkout(ctx);
  jh_firmware_options_t options = {
      .project = jh_cli_path(ctx, a->values[opt_project], ctx->base, true),
      .assembly = a->values[opt_assembly],
      .variant = a->values[opt_variant_option]};
  if (a->present[opt_build_dir])
    options.build_directory =
        jh_cli_path(ctx, a->values[opt_build_dir], ctx->base, true);
  const char *serial = a->values[opt_serial];
  if (!jh_cli_require(ctx,
                      !*serial || jh_firmware_serial_valid(serial) ? HAL_OK
                                                                   : HAL_EINVAL,
                      2, "invalid RP serial number"))
    return 0;
  const bool dry_run = a->present[opt_dry_run];
  const uint32_t timeout =
      (uint32_t)jh_cli_count(ctx, opt_timeout_ms, 0, UINT32_MAX,
                             "--timeout-ms requires an unsigned integer");
  jh_firmware_plan_t plan = {.options = &options,
                             .location = &ctx->location,
                             .failure = &ctx->failure,
                             .data_write = true};
  jb_json_tree_t *tree = NULL;
  jb_json_tree_view_t profile = {0};
  jb_file_data_t bytes = {0};
  jb_temp_dir_t *scratch = NULL;
  jb_string_t managed_search = {0};
  if (!*options.assembly)
    options.assembly = selected_assembly(ctx, options.project);
  if (!options.build_directory &&
      jh_cli_ok(ctx, jb_string_init(&managed_search, jb_heap_allocator())) &&
      jh_cli_ok(
          ctx, jh_compile_managed_cmake_root(root, ctx->base, options.project,
                                             &managed_search, &ctx->failure)) &&
      jb_string_size(&managed_search) != 0)
    plan.search_directory = jb_string_data(&managed_search);
  if (!jh_cli_require(ctx, *options.assembly ? HAL_OK : HAL_ECONFIG, 2,
                      "select the completed build with --assembly") ||
      !jh_cli_source(ctx,
                     options.build_directory ? options.build_directory : "") ||
      !jh_cli_ok(ctx, jh_list_init(&plan.strings)) ||
      !jh_cli_ok(ctx, jh_firmware_load_build(&plan)) ||
      !jh_cli_require(ctx,
                      strncmp(plan.target, "rp", 2) == 0 &&
                              plan.program.begin == plan.address
                          ? HAL_OK
                          : HAL_EUNSUPPORTED,
                      2, "flash data writes require a non-OTA RP build"))
    goto done;
  data_image_t image = {0};
  const char *metadata =
      jh_cli_path(ctx, "jh_flash_data.json", plan.directory, false);
  if (!read_object(ctx, metadata, &tree, &profile) ||
      !data_image(ctx, profile, options.project, &image))
    goto done;
  const hal_status_t read_status =
      jb_file_read(image.file, JH_FIRMWARE_MAX_BYTES, &bytes);
  if (read_status != HAL_OK) {
    (void)jh_cli_source(ctx, image.file);
    (void)jh_cli_error(
        ctx, read_status, 2,
        JH_PARTS(jh_span("cannot read payload: "), jh_span(image.file)));
    goto done;
  }
  /* The range combines the command inputs, payload and build layout. */
  if (!jh_cli_source(ctx, "") || !check_range(ctx, &plan, &image, bytes.length))
    goto done;
  const char *tool = picotool(ctx, root, plan.tool);
  if (ctx->failure.status != HAL_OK)
    goto done;
  char address[16], digest[65];
  (void)snprintf(address, sizeof address, "0x%08" PRIx64, image.address);
  jh_sha256_data_hex(bytes.data, bytes.length, digest);
  const char *file = image.file;
  if (!dry_run) {
    if (!jh_cli_source(ctx, "") || !jh_cli_install_cancellation(ctx) ||
        !jh_cli_ok(ctx, jh_process_scratch(&scratch, &ctx->failure)))
      goto done;
    file = jh_cli_path(ctx, "payload.bin", jb_temp_dir_path(scratch), false);
    bool changed = false;
    if (!jh_cli_source(ctx, file) ||
        !jh_cli_ok(ctx, jb_file_write_atomic(file, bytes.data, bytes.length,
                                             false, &changed)))
      goto done;
  }
  const data_commands_t command = commands(file, address, serial);
  if (dry_run ||
      (run(ctx, tool, command.load, timeout, "bootsel") &&
       run(ctx, tool, command.verify, timeout, NULL) &&
       (!image.reboot || run(ctx, tool, command.reboot, timeout, "running")) &&
       jh_cli_source(ctx, jb_temp_dir_path(scratch)) &&
       jh_cli_ok(ctx, jb_temp_dir_remove(&scratch))))
    result(ctx, &image, tool, address, digest, bytes.length, &command, dry_run);
done:
  if (scratch != NULL)
    (void)jh_cli_ok(ctx, jb_temp_dir_remove(&scratch));
  jb_file_release(&bytes);
  jb_string_destroy(&managed_search);
  jb_json_tree_destroy(tree);
  jh_list_destroy(&plan.strings);
  return 0;
}
