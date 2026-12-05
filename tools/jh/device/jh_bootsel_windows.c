#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "jh_bootsel_internal.h"
#include "jh_process_support.h"
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <windows.h>

static hal_status_t io_error(DWORD error) {
  switch (error) {
  case ERROR_ACCESS_DENIED:
  case ERROR_WRITE_PROTECT:
  case ERROR_SHARING_VIOLATION:
    return HAL_EPERM;
  case ERROR_NOT_READY:
  case ERROR_PATH_NOT_FOUND:
  case ERROR_FILE_NOT_FOUND:
  case ERROR_DEVICE_NOT_CONNECTED:
  case ERROR_INVALID_DRIVE:
  case ERROR_NO_MEDIA_IN_DRIVE:
    return HAL_ENOENT;
  case ERROR_NOT_ENOUGH_MEMORY:
  case ERROR_OUTOFMEMORY:
    return HAL_ENOMEM;
  default:
    return HAL_EIO;
  }
}

hal_status_t jh_bootsel_windows_record(jb_vector_t *records, const char *guid,
                                       const char *mount, const char *label,
                                       const char *filesystem,
                                       uint32_t serial) {
  const char *fat = _stricmp(filesystem, "FAT32") == 0 ? "FAT32"
                    : _stricmp(filesystem, "FAT") == 0 ? "FAT"
                                                       : NULL;
  if (!fat || !*guid || !*mount || !jh_bootsel_label(label, strlen(label)))
    return HAL_OK;
  hal_status_t status = jh_bootsel_add(records, guid, mount, guid, label, fat);
  if (status == HAL_OK) {
    jh_bootsel_volume_t *v = jb_vector_at(records, jb_vector_size(records) - 1);
    v->device = serial;
  }
  return status;
}

static int guid_order(const void *first, const void *second) {
  const jh_bootsel_volume_t *a = first, *b = second;
  return _stricmp(jb_string_data(&a->path), jb_string_data(&b->path));
}

hal_status_t jh_bootsel_host_scan(const jh_bootsel_control_t *control,
                                  jb_vector_t *records) {
  DWORD drives = GetLogicalDrives();
  if (drives == 0)
    return io_error(GetLastError());
  DWORD previous = 0;
  BOOL suppressed = SetThreadErrorMode(SEM_FAILCRITICALERRORS, &previous);
  jb_string_t guid = {0}, label = {0}, fs = {0};
  (void)jb_string_init(&guid, jb_heap_allocator());
  (void)jb_string_init(&label, jb_heap_allocator());
  (void)jb_string_init(&fs, jb_heap_allocator());
  hal_status_t status = HAL_OK;
  for (unsigned i = 0; i < 26 && status == HAL_OK; ++i) {
    uint32_t timeout;
    status = jh_bootsel_check(control, &timeout);
    if (status != HAL_OK)
      break;
    if (!(drives & (1UL << i)))
      continue;
    wchar_t root[] = L"A:\\", name[MAX_PATH + 1], type[MAX_PATH + 1],
            guid_name[51];
    root[0] = (wchar_t)(L'A' + i);
    /* A volume query on a network or optical drive can block past the
     * deadline. The ROM drive is a local disk, removable or fixed. */
    const UINT kind = GetDriveTypeW(root);
    if (kind != DRIVE_REMOVABLE && kind != DRIVE_FIXED)
      continue;
    DWORD serial;
    if (!GetVolumeInformationW(root, name, COUNTOF(name), &serial, NULL, NULL,
                               type, COUNTOF(type)) ||
        !GetVolumeNameForVolumeMountPointW(root, guid_name, COUNTOF(guid_name)))
      continue;
    char mount[] = "A:\\";
    mount[0] = (char)('A' + i);
    status = jh_win_utf8_text(guid_name, &guid);
    if (status == HAL_OK)
      status = jh_win_utf8_text(name, &label);
    if (status == HAL_OK)
      status = jh_win_utf8_text(type, &fs);
    if (status == HAL_OK)
      status = jh_bootsel_windows_record(records, jb_string_data(&guid), mount,
                                         jb_string_data(&label),
                                         jb_string_data(&fs), serial);
    /* Volume labels outside UTF-8 cannot be one of the ROM labels. */
    if (status == HAL_EPROTO)
      status = HAL_OK;
  }
  if (suppressed)
    (void)SetThreadErrorMode(previous, NULL);
  jb_string_destroy(&guid);
  jb_string_destroy(&label);
  jb_string_destroy(&fs);
  if (status == HAL_OK && jb_vector_size(records) > 1)
    qsort(jb_vector_data(records), jb_vector_size(records),
          sizeof(jh_bootsel_volume_t), guid_order);
  return status;
}

hal_status_t jh_bootsel_host_mount(const jh_bootsel_control_t *control,
                                   const jh_bootsel_volume_t *block) {
  (void)control;
  (void)block;
  /* Windows lists volumes already assigned a drive root. */
  return HAL_ENOENT;
}

static bool device_basename(const wchar_t *name) {
  size_t end = wcscspn(name, L".");
  while (end && name[end - 1] == L' ')
    --end;
  if (end == 3 && (!_wcsnicmp(name, L"CON", 3) || !_wcsnicmp(name, L"NUL", 3) ||
                   !_wcsnicmp(name, L"AUX", 3) || !_wcsnicmp(name, L"PRN", 3)))
    return true;
  if (end == 4 &&
      (!_wcsnicmp(name, L"COM", 3) || !_wcsnicmp(name, L"LPT", 3))) {
    wchar_t digit = name[3];
    return (digit >= L'0' && digit <= L'9') || digit == 0xb9 || digit == 0xb2 ||
           digit == 0xb3;
  }
  return (end == 6 && !_wcsnicmp(name, L"CONIN$", 6)) ||
         (end == 7 && !_wcsnicmp(name, L"CONOUT$", 7));
}

bool jh_bootsel_windows_filename(const char *filename) {
  wchar_t *wide = NULL;
  const bool valid =
      jh_win_wide_path(filename, &wide) == HAL_OK && !device_basename(wide);
  free(wide);
  return valid;
}

/* Query the file itself before writing. The opened path uses the GUID
 * from the current kernel inventory, so reassignment of a letter cannot
 * redirect creation to another drive. */
static hal_status_t check_file(HANDLE file, const jh_bootsel_volume_t *volume,
                               uint64_t *size) {
  BY_HANDLE_FILE_INFORMATION info;
  if (!GetFileInformationByHandle(file, &info))
    return io_error(GetLastError());
  if (GetFileType(file) != FILE_TYPE_DISK)
    return HAL_EPERM;
  if (info.dwFileAttributes &
      (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
    return HAL_EPERM;
  if (info.dwVolumeSerialNumber != volume->device)
    return HAL_ENOENT;
  *size = ((uint64_t)info.nFileSizeHigh << 32) | info.nFileSizeLow;
  return HAL_OK;
}

hal_status_t jh_bootsel_host_write(const jh_bootsel_control_t *control,
                                   const jh_bootsel_volume_t *volume,
                                   const char *filename, const void *bytes,
                                   size_t size) {
  if (!jh_bootsel_windows_filename(filename))
    return HAL_EINVAL;
  jb_string_t path = {0};
  (void)jb_string_init(&path, jb_heap_allocator());
  hal_status_t status = jh_join(
      &path, JH_PARTS(jh_string_span(&volume->volume_guid), jh_span(filename)));
  wchar_t *wide = NULL;
  if (status == HAL_OK)
    status = jh_win_wide_path(jb_string_data(&path), &wide);
  jb_string_destroy(&path);
  if (status != HAL_OK)
    return status;
  uint32_t timeout;
  status = jh_bootsel_check(control, &timeout);
  if (status != HAL_OK) {
    free(wide);
    return status;
  }
  DWORD flags = FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT;
  const DWORD access = GENERIC_WRITE | FILE_READ_ATTRIBUTES;
  HANDLE file =
      CreateFileW(wide, access | DELETE, 0, NULL, OPEN_ALWAYS, flags, NULL);
  bool delete_access = file != INVALID_HANDLE_VALUE;
  if (!delete_access && GetLastError() == ERROR_ACCESS_DENIED)
    file = CreateFileW(wide, access, 0, NULL, OPEN_ALWAYS, flags, NULL);
  DWORD open_error = GetLastError();
  free(wide);
  if (file == INVALID_HANDLE_VALUE)
    return io_error(open_error);
  uint64_t original_size = 0;
  status = check_file(file, volume, &original_size);
  if (status == HAL_OK)
    status = jh_bootsel_check(control, &timeout);
  size_t offset = 0;
  while (status == HAL_OK && offset < size) {
    status = jh_bootsel_check(control, NULL);
    if (status != HAL_OK)
      break;
    size_t remain = size - offset;
    DWORD amount = (DWORD)(remain > 65536 ? 65536 : remain), written = 0;
    BOOL ok =
        WriteFile(file, (const char *)bytes + offset, amount, &written, NULL);
    offset += written;
    if (!ok)
      status = io_error(GetLastError());
    else if (written != amount)
      status = HAL_EIO;
  }
  /* With no delete access, also trim any old tail after a partial write. */
  if ((status == HAL_OK || (offset && !delete_access)) &&
      original_size > offset && !SetEndOfFile(file) && status == HAL_OK)
    status = io_error(GetLastError());
  if (status == HAL_OK && !FlushFileBuffers(file))
    status = io_error(GetLastError());
  if (status != HAL_OK && delete_access &&
      (offset != 0 || open_error != ERROR_ALREADY_EXISTS)) {
    FILE_DISPOSITION_INFO remove = {TRUE};
    (void)SetFileInformationByHandle(file, FileDispositionInfo, &remove,
                                     sizeof remove);
  }
  if (!CloseHandle(file) && status == HAL_OK)
    status = io_error(GetLastError());
  return status;
}
