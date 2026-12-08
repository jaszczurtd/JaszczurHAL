#!/usr/bin/env python3
"""Check the ESP-IDF project templates and CMake dispatcher."""

from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from repo_root import repo_root

ROOT = repo_root(sys.argv, __file__)


class CommandContractTests(unittest.TestCase):
    def test_phase0_fixture_uses_generated_build_inputs(self) -> None:
        fixture = ROOT / "tests/fixtures/esp_idf_phase0"
        self.assertFalse((fixture / "CMakeLists.txt").exists())
        self.assertFalse((fixture / "main/CMakeLists.txt").exists())
        self.assertFalse((fixture / "sdkconfig.defaults").exists())

    def test_templates_use_neutral_generated_contract(self) -> None:
        component = (
            ROOT / "cmake/esp-idf/components/jaszczurhal/CMakeLists.txt"
        ).read_text(encoding="utf-8")
        project = (ROOT / "cmake/esp-idf/project/CMakeLists.txt").read_text(
            encoding="utf-8"
        )
        main = (ROOT / "cmake/esp-idf/project/main/CMakeLists.txt").read_text(
            encoding="utf-8"
        )
        combined = component + project + main
        self.assertNotIn("PHASE0", combined)
        self.assertIn("JH_ESP_IDF_PROJECT_CONFIG", combined)
        self.assertIn("JH_ESP_IDF_GENERATED_DIR", combined)
        self.assertIn("JH_ESP_IDF_COMPONENT_SOURCES", component)
        self.assertIn("JH_ESP_IDF_COMPONENT_PRIV_REQUIRES", component)
        self.assertIn("jh_link_contract_reference.c", main)
        self.assertIn("jaszczurhal esp_system esp_psram spi_flash", main)

    def test_generic_cmake_dispatcher_delegates_esp_idf_before_project(self) -> None:
        dispatcher = (
            ROOT / "cmake/jh_firmware_project/CMakeLists.txt"
        ).read_text(encoding="utf-8")
        self.assertIn('JH_TARGET STREQUAL "esp32s3"', dispatcher)
        self.assertIn("scripts/jh esp build --root", dispatcher)
        self.assertIn("ESP-IDF pre-project bootstrap", dispatcher)

        with tempfile.TemporaryDirectory(prefix="jh-esp-dispatch-") as text:
            project = Path(text)
            (project / "app.c").write_text("void app_start(void) {}\n")
            completed = subprocess.run(
                [
                    "cmake",
                    "-S",
                    str(ROOT / "cmake/jh_firmware_project"),
                    "-B",
                    str(project / ".build/dispatcher"),
                    "-DJH_TARGET=esp32s3",
                    "-DJH_BOARD=waveshare-esp32-s3-zero",
                    f"-DJH_PROJECT_DIR={project}",
                    # The configure generators run this interpreter, not
                    # whichever python a host PATH happens to provide.
                    f"-DPython3_EXECUTABLE={sys.executable}",
                ],
                check=False,
                capture_output=True,
                text=True,
            )
            output = completed.stdout + completed.stderr
            self.assertNotEqual(completed.returncode, 0)
            self.assertIn("ESP-IDF pre-project bootstrap", output)
            self.assertNotIn("Unsupported JH_TARGET='esp32s3'", output)


if __name__ == "__main__":
    unittest.main(argv=[sys.argv[0]])
