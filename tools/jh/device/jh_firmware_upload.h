#ifndef JH_FIRMWARE_UPLOAD_H
#define JH_FIRMWARE_UPLOAD_H

/** @file jh_firmware_upload.h
 * Program an STM32 ELF through OpenOCD on the host. */
#include "jh_failure.h"
#include <jb/process.h>

/** Borrowed inputs. Tool is the OpenOCD executable name or path. Serial, if
 * supplied, selects an exact probe. A timeout of zero waits indefinitely. */
typedef struct {
  const char *base, *file, *tool, *interface_file, *target_file, *serial;
  uint32_t timeout_ms;
  jb_process_output_fn log;
  jb_cancel_fn canceled;
  void *context;
} jh_firmware_upload_options_t;

/** Stage a private copy of a little-endian ARM executable ELF, then erase,
 * program, verify and restart the target. Returns HAL_OK after all four
 * operations complete. Process is cleared before validation. */
hal_status_t jh_firmware_upload(const jh_firmware_upload_options_t *options,
                                jb_process_result_t *process,
                                jh_failure_t *failure);
#endif
