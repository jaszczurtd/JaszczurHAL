#include "hal/security/hal_crypto.h"
#include "jh_cli_internal.h"
#include <jb/file.h>
#include <jb/filesystem.h>
#include <stdlib.h>
#include <string.h>

static bool c_identifier(const char *text) {
  static const char initial[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_";
  return text[0] && strchr(initial, text[0]) &&
         strspn(text + 1, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"
                          "_0123456789") == strlen(text + 1);
}

static hal_status_t declaration(jb_string_t *out, const char *name,
                                const jb_file_data_t *input, size_t width,
                                const char *newline) {
  size_t encoded = hal_base64_encoded_len(input->length);
  if (input->length && !encoded)
    return HAL_EOVERFLOW;
  char *base64 = malloc(encoded + 1);
  if (base64 == NULL)
    return HAL_ENOMEM;
  hal_status_t status = hal_base64_encode(input->data, input->length, base64,
                                          encoded + 1, &encoded)
                            ? HAL_OK
                            : HAL_EIO;
  jh_put(out, &status, "static const char ");
  jh_put(out, &status, name);
  jh_put(out, &status, "[] =");
  jh_put(out, &status, newline);
  size_t offset = 0;
  while (status == HAL_OK) {
    const size_t remaining = encoded - offset;
    const size_t count = remaining < width ? remaining : width;
    jh_put(out, &status, "    \"");
    jh_put_span(out, &status, (jb_json_span_t){base64 + offset, count});
    jh_put(out, &status, count == remaining ? "\";" : "\"");
    jh_put(out, &status, newline);
    offset += count;
    if (offset == encoded)
      break;
  }
  free(base64);
  return status;
}

int jh_cli_image_base64(jh_cli_t *ctx) {
  if (!jh_cli_value(ctx, opt_file, "artifact image-base64 requires --file"))
    return 0;
  const char *name =
      ctx->args.present[opt_name] ? ctx->args.values[opt_name] : "image";
  const size_t width = jh_cli_count(ctx, opt_line_width, 96, SIZE_MAX,
                                    "--line-width must be greater than 0");
  if (!jh_cli_require(ctx, c_identifier(name) && width ? HAL_OK : HAL_EINVAL, 2,
                      c_identifier(name) ? "--line-width must be greater than 0"
                                         : "invalid C identifier"))
    return 0;
  const char *path =
      jh_cli_path(ctx, ctx->args.values[opt_file], ctx->base, false);
  jb_file_data_t input = {0};
  jb_string_t text = {0};
  const bool file = ctx->args.present[opt_output];
  const char *newline = "\n";
#ifdef _WIN32
  if (file)
    newline = "\r\n";
#endif
  const hal_status_t read = ctx->failure.status == HAL_OK
                                ? jb_file_read(path, SIZE_MAX, &input)
                                : ctx->failure.status;
  if (read != HAL_OK)
    (void)jh_cli_error(ctx, read, 1,
                       JH_PARTS(jh_span("cannot read "), jh_span(path)));
  if (ctx->failure.status == HAL_OK &&
      jh_cli_ok(ctx, jb_string_init(&text, jb_heap_allocator())) &&
      jh_cli_ok(ctx, declaration(&text, name, &input, width, newline))) {
    if (file) {
      bool changed = false;
      const char *output =
          jh_cli_path(ctx, ctx->args.values[opt_output], ctx->base, true);
      const char *parent = jh_cli_path(ctx, "..", output, false);
      jb_fs_info_t info = {0};
      hal_status_t write = ctx->failure.status == HAL_OK
                               ? jb_fs_status(parent, true, &info)
                               : ctx->failure.status;
      if (write == HAL_OK)
        write =
            info.kind == JB_FS_DIRECTORY
                ? jb_file_write_atomic(output, jb_string_data(&text),
                                       jb_string_size(&text), false, &changed)
                : HAL_ETYPE;
      if (write != HAL_OK)
        (void)jh_cli_error(ctx, write, 1,
                           JH_PARTS(jh_span("cannot write "), jh_span(output)));
    } else if (!ctx->json) {
      (void)jh_cli_stdout(ctx, jh_string_span(&text));
    }
    if (ctx->json && ctx->failure.status == HAL_OK) {
      const size_t size =
          file ? strlen(ctx->args.values[opt_output]) : jb_string_size(&text);
      if (jh_cli_require(ctx,
                         size <= (SIZE_MAX - 512) / 6 ? HAL_OK : HAL_EOVERFLOW,
                         4, "image declaration is too large for JSON")) {
        jh_result_begin(ctx, 6 * size + 512, 16);
        jh_result_text(ctx, "command", "artifact.image-base64");
        jh_result_text(ctx, "status", "HAL_OK");
        jh_result_text(ctx, "name", name);
        if (file)
          jh_result_text(ctx, "output", ctx->args.values[opt_output]);
        else
          jh_result_text(ctx, "declaration", jb_string_data(&text));
        (void)jh_result_finish(ctx);
      }
    }
  }
  jb_string_destroy(&text);
  jb_file_release(&input);
  return 0;
}
