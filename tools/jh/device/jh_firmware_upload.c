#include "jh_firmware_upload.h"
#include "hal/core/jh_endian.h"
#include "jh_firmware_internal.h"
#include "jh_process_support.h"
#include <jb/filesystem.h>
#include <stdio.h>
#include <string.h>

static bool stm32_image(const jb_file_data_t *image) {
  static const uint8_t elf32_le[] = {0x7f, 'E', 'L', 'F', 1, 1, 1};
  return image->length >= 52 &&
         memcmp(image->data, elf32_le, sizeof elf32_le) == 0 &&
         jh_load_le16(image->data + 16) == 2 && /* ET_EXEC */
         jh_load_le16(image->data + 18) == 40;  /* EM_ARM */
}

/* Substitute the path as one Tcl word. OpenOCD's program helper evaluates the
 * filename twice, so issue its steps directly with a Tcl variable. */
static hal_status_t openocd_script(const char *file, jb_string_t *script) {
  hal_status_t status = jb_string_init(script, jb_heap_allocator());
  jh_put(script, &status, "set image \"");
  for (const char *c = file; *c && status == HAL_OK; ++c) {
    if (strchr("\\\"$[]", *c))
      jh_put(script, &status, "\\");
    jh_put_span(script, &status, ((jb_json_span_t){c, 1}));
  }
  jh_put(script, &status,
         "\"; if {[catch {init; reset init; echo {** Programming Started **}; "
         "flash write_image erase $image; echo {** Verify Started **}; "
         "verify_image $image; echo {** Verified OK **}; poll off; "
         "reset run} message]} {echo $message; shutdown error}; shutdown");
  return status;
}

static hal_status_t stage_image(const char *source, jb_temp_dir_t **directory,
                                jb_string_t *path, jh_failure_t *failure) {
  jb_fs_info_t info = {0};
  jb_file_data_t bytes = {0};
  hal_status_t status = jb_fs_status(source, true, &info);
  if (status != HAL_OK)
    return jh_fail(
        failure, status, 3,
        JH_PARTS(jh_span("cannot inspect upload image: "), jh_span(source)));
  if (info.kind != JB_FS_REGULAR)
    return jh_fail(failure, HAL_ETYPE, 2,
                   JH_PARTS(jh_span("upload image is not a regular file: "),
                            jh_span(source)));
  status = jb_file_read(source, JH_FIRMWARE_MAX_BYTES, &bytes);
  if (status != HAL_OK)
    status = jh_fail(
        failure, status, 3,
        JH_PARTS(jh_span("cannot read upload image: "), jh_span(source)));
  if (status == HAL_OK && !stm32_image(&bytes))
    status = jh_fail_text(failure, HAL_EINVAL, 2,
                          "expected a little-endian ARM executable ELF");
  if (status == HAL_OK)
    status = jh_process_scratch(directory, failure);
  if (status == HAL_OK)
    status = jb_string_init(path, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_path_join(jb_temp_dir_path(*directory), "firmware.elf", path);
  bool changed = false;
  if (status == HAL_OK)
    status = jb_file_write_atomic(jb_string_data(path), bytes.data,
                                  bytes.length, false, &changed);
  jb_file_release(&bytes);
  return status;
}

hal_status_t jh_firmware_upload(const jh_firmware_upload_options_t *o,
                                jb_process_result_t *result,
                                jh_failure_t *failure) {
  if (result == NULL || failure == NULL)
    return HAL_EINVAL;
  memset(result, 0, sizeof *result);
  if (o == NULL || o->base == NULL || o->file == NULL || !*o->file ||
      o->tool == NULL || !*o->tool || o->interface_file == NULL ||
      !*o->interface_file || o->target_file == NULL || !*o->target_file)
    return jh_fail_arguments(failure);
  if (o->serial != NULL && !jh_firmware_serial_valid(o->serial))
    return jh_fail_text(failure, HAL_EINVAL, 2,
                        "OpenOCD requires an ASCII probe serial");

  jb_temp_dir_t *staging = NULL;
  jb_string_t path = {0}, script = {0}, tool = {0};
  hal_status_t status = jb_string_init(&tool, jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_process_executable(o->tool, o->base, false, &tool, failure);
  if (status == HAL_OK)
    status = jh_process_check_executable(jb_string_data(&tool), failure);
  if (status == HAL_OK)
    status = stage_image(o->file, &staging, &path, failure);
  if (status == HAL_OK)
    status = openocd_script(jb_string_data(&path), &script);
  if (status != HAL_OK) {
    if (failure->status == HAL_OK)
      status = jh_fail_text(failure, status, 3,
                            "cannot prepare OpenOCD and the upload image");
    goto done;
  }
  char adapter[160];
  const char *arguments[13] = {
      "-c", "gdb_port disabled; tcl_port disabled; telnet_port disabled",
      "-f", o->interface_file,
      "-f", o->target_file,
      "-c", "reset_config srst_only srst_nogate connect_assert_srst"};
  size_t count = 8;
  if (o->serial != NULL) {
    (void)snprintf(adapter, sizeof adapter, "adapter serial %s", o->serial);
    arguments[count++] = "-c";
    arguments[count++] = adapter;
  }
  arguments[count++] = "-c";
  arguments[count] = jb_string_data(&script);
  if (o->canceled && o->canceled(o->context)) {
    status = HAL_ECANCELED;
  } else {
    const jb_process_options_t process = {
        jb_string_data(&tool), arguments, o->base,     NULL,
        o->timeout_ms,         o->log,    o->canceled, o->context};
    status = jb_process_run(&process, result);
    if (status == HAL_OK &&
        (!result->exited || result->exit_code != 0 || result->term_signal != 0))
      status = HAL_EIO;
  }
  if (status != HAL_OK)
    (void)jh_fail_text(failure, status, status == HAL_ECANCELED ? 130 : 3,
                       "OpenOCD upload failed; see tool output");
done:
  if (staging != NULL) {
    const hal_status_t removed = jb_temp_dir_remove(&staging);
    if (status == HAL_OK && removed != HAL_OK)
      status = jh_fail_text(failure, removed, 3,
                            "uploaded and verified; cannot remove staged ELF");
  }
  jb_string_destroy(&tool);
  jb_string_destroy(&script);
  jb_string_destroy(&path);
  return status;
}
