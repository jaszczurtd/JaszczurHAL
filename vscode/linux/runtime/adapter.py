"""Linux host adapter for the JaszczurHAL runtime."""

from __future__ import annotations

import os
from pathlib import Path
import signal
import subprocess
import tempfile


def _read_optional_text(path: Path) -> str:
    try:
        return path.read_text(encoding="utf-8", errors="replace").strip()
    except OSError:
        return ""


class LinuxPlatformAdapter:
    """Linux implementations of process and port ownership operations."""

    @property
    def platform_name(self) -> str:
        return "linux"

    def resolve_serial_port(self, port: str) -> str:
        if not port:
            return port
        try:
            resolved = Path(port).resolve(strict=True)
        except OSError:
            return port
        if resolved.parent == Path("/dev") and resolved.name.startswith("tty"):
            return str(resolved)
        return port

    def process_cmdline(self, pid: int) -> str:
        try:
            raw = Path(f"/proc/{pid}/cmdline").read_bytes().replace(b"\0", b" ").strip()
            return raw.decode("utf-8", errors="replace")
        except Exception:
            return ""

    def process_start_identity(self, pid: int) -> str:
        try:
            stat = Path(f"/proc/{pid}/stat").read_text(encoding="utf-8")
            close_paren = stat.rfind(")")
            fields = stat[close_paren + 2 :].split()
            start_ticks = fields[19]
            boot_id = _read_optional_text(Path("/proc/sys/kernel/random/boot_id"))
            return f"linux:{boot_id}:{start_ticks}"
        except (OSError, IndexError, ValueError):
            return ""

    def port_owner_pids(self, port: str) -> list[int]:
        pids: set[int] = set()
        # lsof without -b stats every open file, so one unreachable network
        # mount blocks it for good; -b/-w skip those calls and the timeout
        # bounds whatever is left. A tool that cannot answer reports no owner.
        for command in (["fuser", port], ["lsof", "-b", "-w", "-t", "--", port]):
            try:
                result = subprocess.run(
                    command,
                    stdout=subprocess.PIPE,
                    stderr=subprocess.DEVNULL,
                    text=True,
                    check=False,
                    timeout=5.0,
                )
            except Exception:
                continue
            for item in result.stdout.split():
                try:
                    pids.add(int(item))
                except ValueError:
                    pass
        return sorted(pids)

    def request_monitor_release(self, pid: int) -> None:
        release_signal = signal.SIGUSR1 if hasattr(signal, "SIGUSR1") else signal.SIGTERM
        os.kill(pid, release_signal)

    def terminate_process(self, pid: int) -> None:
        os.kill(pid, signal.SIGTERM)

    def temporary_directory(self) -> Path:
        return Path(tempfile.gettempdir())


PLATFORM = LinuxPlatformAdapter()
