#include "jh_host_tools.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <fcntl.h>
#include <io.h>
#include <jb/filesystem.h>
#include <windows.h>
#endif

const char *jh_host_env(jh_cli_t *ctx, const char *name) {
  jb_string_t text = {0};
  bool found = false;
  const char *result = "";
  if (jh_cli_ok(ctx, jb_string_init(&text, jb_heap_allocator())) &&
      jh_cli_ok(ctx, jh_process_environment(name, &text, &found)) && found)
    result = jh_cli_text(ctx, JH_PARTS(jh_string_span(&text)));
  jb_string_destroy(&text);
  return result;
}

const char *jh_host_program(jh_cli_t *ctx, const char *name) {
  jb_string_t path = {0};
  const char *result = NULL;
  jh_failure_t failure;
  jh_failure_init(&failure);
  if (jh_cli_ok(ctx, jb_string_init(&path, jb_heap_allocator()))) {
    const hal_status_t status =
        jh_process_executable(name, ctx->base, false, &path, &failure);
    if (status == HAL_OK)
      result = jh_cli_text(ctx, JH_PARTS(jh_string_span(&path)));
    else if (status == HAL_ENOMEM || status == HAL_EOVERFLOW)
      (void)jh_cli_ok(ctx, status);
  }
  jb_string_destroy(&path);
  jh_failure_destroy(&failure);
  return result;
}

typedef struct {
  jh_process_capture_t *capture;
  bool full[2]; /* stdout, stderr */
} capture_prefix_t;

/* Keep the first 16 KiB of each stream and drain the rest. The cut drops a
 * UTF-8 sequence it would split, so the diagnostic stays valid text. */
static hal_status_t capture_prefix(void *context, jb_process_stream_t stream,
                                   const unsigned char *data, size_t length) {
  capture_prefix_t *prefix = context;
  const bool error = stream == JB_PROCESS_STDERR;
  jb_string_t *text = error ? &prefix->capture->error : &prefix->capture->out;
  if (prefix->full[error])
    return HAL_OK;
  const size_t remaining = 16384u - jb_string_size(text);
  const size_t count = length < remaining ? length : remaining;
  (void)jb_string_append(text, (const char *)data, count);
  if (count < length) {
    prefix->full[error] = true;
    size_t size = jb_string_size(text);
    if ((data[count] & 0xc0u) == 0x80u) {
      const unsigned char *kept = (const unsigned char *)jb_string_data(text);
      for (size_t n = 0;
           n < 3 && size != 0 && (kept[size - 1] & 0xc0u) == 0x80u; ++n)
        --size;
      if (size != 0 && kept[size - 1] >= 0xc0u)
        --size;
      (void)jb_string_resize(text, size, '\0');
    }
  }
  return HAL_OK;
}

hal_status_t jh_host_capture_with_cancel(const char *program, const char *cwd,
                                         const char *const *args,
                                         uint32_t timeout,
                                         jb_cancel_fn canceled, bool finish,
                                         jh_process_capture_t *output,
                                         uint32_t *exit_code) {
  *exit_code = UINT32_MAX;
  if (program == NULL)
    return HAL_ENOENT;
  hal_status_t status = jb_string_init(&output->out, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_string_init(&output->error, jb_heap_allocator());
  if (status == HAL_OK) {
    jb_process_result_t result = {0};
    capture_prefix_t prefix = {.capture = output};
    const jb_process_options_t options = {
        .executable = program,
        .arguments = args,
        .working_directory = cwd,
        .timeout_ms = timeout,
        .output = finish ? capture_prefix : jh_process_capture,
        .context = finish ? (void *)&prefix : (void *)output,
        .canceled = canceled};
    status = jb_process_run(&options, &result);
    if (status == HAL_OK && result.exited)
      *exit_code = result.exit_code;
  }
  return status;
}

hal_status_t jh_host_capture(const char *program, const char *cwd,
                             const char *const *args, uint32_t timeout,
                             jh_process_capture_t *output,
                             uint32_t *exit_code) {
  return jh_host_capture_with_cancel(program, cwd, args, timeout,
                                     jh_cli_canceled, false, output, exit_code);
}

void jh_host_capture_destroy(jh_process_capture_t *output) {
  jb_string_destroy(&output->error);
  jb_string_destroy(&output->out);
}

const char *jh_host_output(jh_cli_t *ctx, const char *program, const char *cwd,
                           const char *const *args, uint32_t timeout,
                           uint32_t *exit_code) {
  jh_process_capture_t output = {0};
  const hal_status_t status =
      jh_host_capture(program, cwd, args, timeout, &output, exit_code);
  const char *text = "";
  if (status == HAL_OK) {
    const jb_json_span_t out = jh_string_span(&output.out);
    const jb_json_span_t error = jh_string_span(&output.error);
    text = jh_cli_text(
        ctx, JH_PARTS(*exit_code == 0 || error.length == 0 ? out : error));
  } else if (status == HAL_ENOMEM || status == HAL_EOVERFLOW ||
             status == HAL_ECANCELED) {
    (void)jh_cli_error(ctx, status, status == HAL_ECANCELED ? 130 : 1,
                       JH_PARTS(jh_span("cannot run "), jh_span(program)));
  } else {
    text = hal_status_to_string(status);
  }
  jh_host_capture_destroy(&output);
  return text;
}

static size_t read_confirmation(char *line, size_t capacity) {
#ifdef _WIN32
  const int descriptor = _fileno(stdin);
  const int mode = _setmode(descriptor, _O_BINARY);
  if (mode == -1)
    return 0;
#endif
  size_t used = 0;
  for (int c;
       !jh_cli_canceled(NULL) && (c = fgetc(stdin)) != EOF && c != '\n';) {
    if (used == capacity || c == '\0') {
      used = 0;
      break;
    }
    line[used++] = (char)c;
  }
#ifdef _WIN32
  (void)_setmode(descriptor, mode);
#endif
  return used;
}

bool jh_host_confirm(jh_cli_t *ctx, const char *prompt) {
  char line[64];
  FILE *output = ctx->json ? stderr : stdout;
  if (!jh_cli_require(ctx,
                      fputs(prompt, output) < 0 || fflush(output) != 0 ? HAL_EIO
                                                                       : HAL_OK,
                      3, "cannot write confirmation prompt"))
    return false;
  size_t end = 0;
  if (!jh_cli_canceled(NULL)) {
#ifdef _WIN32
    const HANDLE input = (HANDLE)_get_osfhandle(_fileno(stdin));
    DWORD mode;
    if (GetConsoleMode(input, &mode)) {
      DWORD bytes = 0;
      SetLastError(ERROR_SUCCESS);
      const BOOL read =
          ReadConsoleA(input, line, (DWORD)sizeof line - 1, &bytes, NULL);
      const DWORD error = GetLastError();
      if (!read || (bytes == 0 && error == ERROR_OPERATION_ABORTED)) {
        const bool interrupted = error == ERROR_OPERATION_ABORTED;
        return jh_cli_require(
            ctx, interrupted ? HAL_ECANCELED : HAL_EIO, interrupted ? 130 : 3,
            interrupted ? "confirmation canceled" : "cannot read confirmation");
      }
      if (bytes && line[bytes - 1] == '\n' && memchr(line, '\0', bytes) == NULL)
        end = bytes;
    } else
#endif
      end = read_confirmation(line, sizeof line - 1);
  }
  if (jh_cli_canceled(NULL))
    return jh_cli_require(ctx, HAL_ECANCELED, 130, "confirmation canceled");
  if (end == 0)
    return false;
  line[end] = '\0';
  while (end && isspace((unsigned char)line[end - 1]))
    line[--end] = '\0';
  char *answer = line;
  while (isspace((unsigned char)*answer))
    ++answer;
  for (char *p = answer; *p; ++p)
    if (*p >= 'A' && *p <= 'Z')
      *p = (char)(*p + 'a' - 'A');
  return strcmp(answer, "y") == 0 || strcmp(answer, "yes") == 0;
}

#ifdef _WIN32
/* py.exe parses the raw command line and forwards a quoted "-3" to Python.
 * Let PowerShell pass the selector unquoted and keep the path in UTF-8. */
const char *jh_windows_py3(jh_cli_t *ctx, const char *launcher) {
  if (!launcher)
    return NULL;
  const char *script = jh_cli_text(
      ctx,
      JH_PARTS(jh_span("$p=& "), jh_span(jh_powershell_text(ctx, launcher)),
               jh_span(" -3 -c 'import sys; sys.stdout.buffer.write("
                       "sys.executable.encode())';"
                       "if($LASTEXITCODE -eq 0){[Console]::Write($p)};"
                       "exit $LASTEXITCODE")));
  uint32_t code;
  const char *path = jh_powershell(ctx, script, &code);
  jb_fs_info_t info = {0};
  return code == 0 && jb_fs_status(path, true, &info) == HAL_OK &&
                 info.kind == JB_FS_REGULAR
             ? path
             : NULL;
}

const char *jh_powershell_text(jh_cli_t *ctx, const char *value) {
  wchar_t *wide = NULL;
  jb_string_t result = {0};
  if (jh_cli_ok(ctx, jh_win_wide_path(value, &wide)) &&
      jh_cli_ok(ctx, jb_string_init(&result, jb_heap_allocator()))) {
    hal_status_t status = HAL_OK;
    jh_put(&result, &status, "(-join [char[]]@(");
    for (size_t i = 0; wide[i] && status == HAL_OK; ++i) {
      char number[8];
      (void)snprintf(number, sizeof number, "%s%u", i ? "," : "",
                     (unsigned)wide[i]);
      jh_put(&result, &status, number);
    }
    jh_put(&result, &status, "))");
    (void)jh_cli_ok(ctx, status);
  }
  const char *text = jh_cli_text(ctx, JH_PARTS(jh_string_span(&result)));
  jb_string_destroy(&result);
  free(wide);
  return text;
}

const char *jh_powershell(jh_cli_t *ctx, const char *script,
                          uint32_t *exit_code) {
  const char *system = jh_host_env(ctx, "SystemRoot");
  const char *powershell =
      jh_cli_path(ctx, "System32/WindowsPowerShell/v1.0/powershell.exe",
                  system[0] ? system : "C:/Windows", false);
  const char *command = jh_cli_text(
      ctx,
      JH_PARTS(
          jh_span(
              "$ErrorActionPreference='Stop';"
              "[Console]::OutputEncoding=[Text.UTF8Encoding]::new($false);"),
          jh_span(script)));
  const char *const args[] = {"-NoLogo",  "-NoProfile", "-NonInteractive",
                              "-Command", command,      NULL};
  return jh_host_output(ctx, powershell, ctx->base, args, 120000, exit_code);
}
#endif
