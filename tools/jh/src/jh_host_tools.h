#ifndef JH_HOST_TOOLS_H
#define JH_HOST_TOOLS_H

#include "jh_cli_internal.h"
#include "jh_process_support.h"

const char *jh_host_env(jh_cli_t *ctx, const char *name);
const char *jh_host_program(jh_cli_t *ctx, const char *name);
hal_status_t jh_host_capture(const char *program, const char *cwd,
                             const char *const *args, uint32_t timeout,
                             jh_process_capture_t *output, uint32_t *exit_code);
hal_status_t jh_host_capture_with_cancel(const char *program, const char *cwd,
                                         const char *const *args,
                                         uint32_t timeout,
                                         jb_cancel_fn canceled, bool finish,
                                         jh_process_capture_t *output,
                                         uint32_t *exit_code);
void jh_host_capture_destroy(jh_process_capture_t *output);
const char *jh_host_output(jh_cli_t *ctx, const char *program, const char *cwd,
                           const char *const *args, uint32_t timeout,
                           uint32_t *exit_code);
bool jh_host_confirm(jh_cli_t *ctx, const char *prompt);
const char *jh_code_find(jh_cli_t *ctx, const char *name);
const char *jh_code_call(jh_cli_t *ctx, const char *program, const char *flag,
                         const char *value, uint32_t *code);
bool jh_code_has_extension(const char *list, const char *id);
#ifdef _WIN32
const char *jh_windows_py3(jh_cli_t *ctx, const char *launcher);
const char *jh_powershell_text(jh_cli_t *ctx, const char *value);
const char *jh_powershell(jh_cli_t *ctx, const char *script,
                          uint32_t *exit_code);
#endif
#endif
