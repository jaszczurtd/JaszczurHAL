#!/usr/bin/env python3
"""Host contracts for the link_libraries/ runners and their dispatcher."""

from __future__ import annotations

from pathlib import Path
import subprocess
import sys


from repo_root import repo_root  # noqa: E402

ROOT = repo_root(sys.argv, __file__)
sys.path.insert(0, str(ROOT / "scripts"))

import board_registry


def require(condition: bool, message: str) -> None:
    if not condition:
        raise AssertionError(message)


RUNNER_BY_PROVIDER = {
    "pico-sdk": ("build_rp_pico_lib.sh", "rp_pico_lib"),
    "jh-stm32-baremetal": ("build_stm32_lib.sh", "stm32_lib"),
    "esp-idf": ("build_esp32_lib.sh", "esp32_lib"),
}
COMMON_OPTIONS = (
    "--target",
    "--board",
    "--all-features",
    "--library-only",
    "--freertos",
    "--project-config",
    "-D",
    "--output",
    "--clean",
    "--jobs",
)

# tests/test_board_registry.cmake checks the runner and native target facts
# for every supported target.
require(
    set(board_registry.LINK_LIBRARY_PROVIDERS) == set(RUNNER_BY_PROVIDER),
    "board_registry.LINK_LIBRARY_PROVIDERS drifted from the runner table",
)

helper = (ROOT / "scripts" / "lib" / "build_artifacts.sh").read_text(encoding="utf-8")
for provider, (script, _) in RUNNER_BY_PROVIDER.items():
    require(
        f"{provider}) echo \"{script}\"" in helper,
        f"shared helper does not map {provider} to {script}",
    )
    text = (ROOT / "scripts" / script).read_text(encoding="utf-8")
    # The runner checks its provider and launches jh library build, which
    # validates the definitions and constrains the output directory
    # (tools/jh/tests/check_library.cmake).
    require("jh_launch_library_build" in text, f"{script} does not launch jh library build")
    require("--platform" not in text, f"{script} still exposes --platform")
    usage = text.split("USAGE", 2)[1]
    for option in COMMON_OPTIONS:
        require(option in usage, f"{script} usage does not document {option}")
# The shared launcher reads the target facts and starts jh library build.
for fragment in ("jh_target_facts", "library build"):
    require(fragment in helper, f"build_artifacts.sh launcher does not use {fragment}")

dispatcher = (ROOT / "scripts" / "build_link_library.sh").read_text(encoding="utf-8")
require(
    "jh_link_library_runner" in dispatcher and 'exec "${SCRIPT_DIR}/${RUNNER}"' in dispatcher,
    "dispatcher does not select and exec the family runner",
)
for relative in ("runalltests.sh", ".github/workflows/ci.yml"):
    text = (ROOT / relative).read_text(encoding="utf-8")
    require("--platform" not in text, f"{relative} still passes --platform")
    require("rp_native" not in text, f"{relative} still names the removed rp_native layout")

probe_dir = ROOT / "link_libraries" / "esp32_lib"
probe = (probe_dir / "link_probe.c").read_text(encoding="utf-8")
for symbol in ("void app_start(void)", "void app_task0(void)", "void app_task1(void)"):
    require(symbol in probe, f"ESP32 link probe does not define {symbol}")
require(
    (probe_dir / "hal_project_config.h").is_file(),
    "ESP32 link probe has no hal_project_config.h",
)
esp32_runner = (ROOT / "scripts" / "build_esp32_lib.sh").read_text(encoding="utf-8")
for fragment in (
    "libJaszczurHAL.a",
    "include/generated",
    "--project-config",
    "--all-features",
):
    require(fragment in esp32_runner, f"ESP32 runner is missing {fragment!r}")
# The launcher's jh library build publishes the ESP-IDF component archive.
esp32_library = (ROOT / "tools" / "jh" / "build" / "jh_library_build.c").read_text(
    encoding="utf-8")
for fragment in ("/esp-idf/jaszczurhal/libjaszczurhal.a", "/libJaszczurHAL.a",
                 "/include/generated", "link_libraries/esp32_lib"):
    require(fragment in esp32_library,
            f"jh library build of ESP-IDF targets is missing {fragment!r}")

if sys.platform != "win32":
    result = subprocess.run(
        [str(ROOT / "scripts" / "build_link_library.sh"), "--target", "mock"],
        check=False,
        capture_output=True,
        text=True,
    )
    require(
        result.returncode != 0 and "no linkable-library runner" in result.stderr,
        "dispatcher accepted the host mock target",
    )
    result = subprocess.run(
        [str(ROOT / "scripts" / "build_link_library.sh"), "--target", "esp32s3", "--help"],
        check=False,
        capture_output=True,
        text=True,
    )
    require(
        result.returncode == 0 and "build_esp32_lib.sh" in result.stdout,
        "dispatcher did not forward --help to the ESP-IDF runner",
    )
    result = subprocess.run(
        [str(ROOT / "scripts" / "build_stm32_lib.sh"), "--target", "rp2040"],
        check=False,
        capture_output=True,
        text=True,
    )
    require(
        result.returncode != 0 and "build_link_library.sh" in result.stderr,
        "STM32 runner accepted a Pico SDK target",
    )

print("link_libraries runner contracts verified")
