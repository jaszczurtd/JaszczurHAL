"""Native Windows adapter for port and process ownership."""

from __future__ import annotations

from pathlib import Path
import re
import sys
import tempfile

from vscode.runtime.platform_api import (
    PlatformOperationUnsupported,
)


_COM_PORT = re.compile(r"^(?:\\\\\.\\)?COM([1-9][0-9]*)$", re.IGNORECASE)


def normalize_com_port(port: str) -> str:
    """Return the stable pyserial spelling for COM ports, including COM10+."""

    value = str(port or "").strip().replace("/", "\\")
    match = _COM_PORT.fullmatch(value)
    return f"COM{int(match.group(1))}" if match else value


class WindowsPlatformAdapter:
    """Windows COM, process, locking, and runtime-path operations."""

    @property
    def platform_name(self) -> str:
        return "windows"

    def resolve_serial_port(self, port: str) -> str:
        return normalize_com_port(port)

    @staticmethod
    def _kernel32():
        if sys.platform != "win32":
            raise PlatformOperationUnsupported("Windows process APIs require a Windows host")
        import ctypes
        from ctypes import wintypes

        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
        kernel32.OpenProcess.restype = wintypes.HANDLE
        kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
        kernel32.CloseHandle.restype = wintypes.BOOL
        kernel32.QueryFullProcessImageNameW.argtypes = [
            wintypes.HANDLE,
            wintypes.DWORD,
            wintypes.LPWSTR,
            ctypes.POINTER(wintypes.DWORD),
        ]
        kernel32.QueryFullProcessImageNameW.restype = wintypes.BOOL
        kernel32.GetProcessTimes.argtypes = [
            wintypes.HANDLE,
            ctypes.POINTER(wintypes.FILETIME),
            ctypes.POINTER(wintypes.FILETIME),
            ctypes.POINTER(wintypes.FILETIME),
            ctypes.POINTER(wintypes.FILETIME),
        ]
        kernel32.GetProcessTimes.restype = wintypes.BOOL
        kernel32.TerminateProcess.argtypes = [wintypes.HANDLE, wintypes.UINT]
        kernel32.TerminateProcess.restype = wintypes.BOOL
        return kernel32

    def process_cmdline(self, pid: int) -> str:
        if pid <= 0:
            return ""
        try:
            import ctypes
            from ctypes import wintypes

            kernel32 = self._kernel32()
            handle = kernel32.OpenProcess(0x1000, False, pid)
            if not handle:
                return ""
            try:
                capacity = wintypes.DWORD(32768)
                buffer = ctypes.create_unicode_buffer(capacity.value)
                if not kernel32.QueryFullProcessImageNameW(
                    handle, 0, buffer, ctypes.byref(capacity)
                ):
                    return ""
                return buffer.value
            finally:
                kernel32.CloseHandle(handle)
        except (OSError, ValueError):
            return ""

    def process_start_identity(self, pid: int) -> str:
        if pid <= 0:
            return ""
        try:
            import ctypes
            from ctypes import wintypes

            kernel32 = self._kernel32()
            handle = kernel32.OpenProcess(0x1000, False, pid)
            if not handle:
                return ""
            try:
                creation = wintypes.FILETIME()
                exit_time = wintypes.FILETIME()
                kernel_time = wintypes.FILETIME()
                user_time = wintypes.FILETIME()
                if not kernel32.GetProcessTimes(
                    handle,
                    ctypes.byref(creation),
                    ctypes.byref(exit_time),
                    ctypes.byref(kernel_time),
                    ctypes.byref(user_time),
                ):
                    return ""
                timestamp = (creation.dwHighDateTime << 32) | creation.dwLowDateTime
                return f"windows:{timestamp}"
            finally:
                kernel32.CloseHandle(handle)
        except (OSError, ValueError):
            return ""

    def port_owner_pids(self, port: str) -> list[int]:
        del port
        return []

    def request_monitor_release(self, pid: int) -> None:
        del pid

    def terminate_process(self, pid: int) -> None:
        import ctypes

        kernel32 = self._kernel32()
        handle = kernel32.OpenProcess(0x0001 | 0x1000, False, pid)
        if not handle:
            error = ctypes.get_last_error()
            if error == 5:
                raise PermissionError(pid)
            raise ProcessLookupError(pid)
        try:
            if not kernel32.TerminateProcess(handle, 1):
                error = ctypes.get_last_error()
                if error == 5:
                    raise PermissionError(pid)
                raise OSError(error, "TerminateProcess failed")
        finally:
            kernel32.CloseHandle(handle)

    def temporary_directory(self) -> Path:
        return Path(tempfile.gettempdir())


PLATFORM = WindowsPlatformAdapter()
