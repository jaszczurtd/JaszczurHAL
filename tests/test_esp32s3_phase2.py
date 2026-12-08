#!/usr/bin/env python3
"""Host-side tests for the ESP32-S3 Phase 2 integration."""

from __future__ import annotations

import json
from pathlib import Path
import sys
import tempfile
import unittest

from source_assertions import source_has_fragment


from repo_root import repo_root  # noqa: E402

ROOT = repo_root(sys.argv, __file__)
SCRIPTS = ROOT / "scripts"
sys.path.insert(0, str(SCRIPTS))


import generate_board_config  # noqa: E402


class Phase2RegistryAndBuildModelTests(unittest.TestCase):
    def test_registry_preserves_phase2_features_in_phase3_boundary(self) -> None:
        target = json.loads(
            (ROOT / "boards/targets/esp32s3.json").read_text(encoding="utf-8")
        )
        board = json.loads(
            (ROOT / "boards/profiles/waveshare-esp32-s3-zero.json").read_text(
                encoding="utf-8"
            )
        )
        self.assertEqual(target["status"], "supported")
        self.assertEqual(board["status"], "supported")
        self.assertEqual(
            target["supportedFeatures"],
            [
                "HAL_ENABLE_A7670",
                "HAL_ENABLE_ADC_SCAN",
                "HAL_ENABLE_ADP5360",
                "HAL_ENABLE_APP_TASK1",
                "HAL_ENABLE_BH1750",
                "HAL_ENABLE_BLE",
                "HAL_ENABLE_BSD_SOCKETS",
                "HAL_ENABLE_CAN",
                "HAL_ENABLE_CELLULAR_MODEM",
                "HAL_ENABLE_CJSON",
                "HAL_ENABLE_COMMAND_ROUTER",
                "HAL_ENABLE_CRC",
                "HAL_ENABLE_CRYPTO",
                "HAL_ENABLE_DACLESS",
                "HAL_ENABLE_DHT",
                "HAL_ENABLE_DIGIPOT",
                "HAL_ENABLE_DISPLAY",
                "HAL_ENABLE_DMA_PWM_AUDIO",
                "HAL_ENABLE_DS18B20",
                "HAL_ENABLE_DS3231",
                "HAL_ENABLE_EXTERNAL_ADC",
                "HAL_ENABLE_FAT",
                "HAL_ENABLE_FREERTOS",
                "HAL_ENABLE_GC9A01",
                "HAL_ENABLE_GPS",
                "HAL_ENABLE_HC595",
                "HAL_ENABLE_HD44780",
                "HAL_ENABLE_HTTP_CLIENT",
                "HAL_ENABLE_HTTP_FILES",
                "HAL_ENABLE_HTTP_SERVER",
                "HAL_ENABLE_I2C",
                "HAL_ENABLE_I2C_10BIT",
                "HAL_ENABLE_I2C_SLAVE",
                "HAL_ENABLE_I2C_SLAVE_SNAPSHOT",
                "HAL_ENABLE_ILI9341",
                "HAL_ENABLE_IRSMALL_DECODER",
                "HAL_ENABLE_JPEG",
                "HAL_ENABLE_JPEG_AS_BASE64",
                "HAL_ENABLE_MAX5395",
                "HAL_ENABLE_MAX6675",
                "HAL_ENABLE_MCP23017",
                "HAL_ENABLE_MCP2515",
                "HAL_ENABLE_MCP251XFD",
                "HAL_ENABLE_MCP3221",
                "HAL_ENABLE_MCP401X",
                "HAL_ENABLE_MCP4725",
                "HAL_ENABLE_MCP9600",
                "HAL_ENABLE_MFRC522",
                "HAL_ENABLE_MQTT",
                "HAL_ENABLE_NETWORK_CORE",
                "HAL_ENABLE_NET_COMMANDS",
                "HAL_ENABLE_NET_CONSOLE",
                "HAL_ENABLE_NOTIFY",
                "HAL_ENABLE_NOTIFY_TELEGRAM",
                "HAL_ENABLE_ONEWIRE",
                "HAL_ENABLE_OTA",
                "HAL_ENABLE_PCA9654E",
                "HAL_ENABLE_PCF8563",
                "HAL_ENABLE_PCF8574",
                "HAL_ENABLE_PCNT",
                "HAL_ENABLE_PGA2311",
                "HAL_ENABLE_PN532",
                "HAL_ENABLE_PNG",
                "HAL_ENABLE_PNG_AS_BASE64",
                "HAL_ENABLE_PULSE_CAPTURE",
                "HAL_ENABLE_PWM_FREQ",
                "HAL_ENABLE_RGB_LED",
                "HAL_ENABLE_RTC",
                "HAL_ENABLE_SERIAL_COMMANDS",
                "HAL_ENABLE_SPI",
                "HAL_ENABLE_SSD1306",
                "HAL_ENABLE_SSD1331",
                "HAL_ENABLE_SSD135X",
                "HAL_ENABLE_SSD16XX",
                "HAL_ENABLE_ST7567",
                "HAL_ENABLE_ST7735",
                "HAL_ENABLE_ST7789",
                "HAL_ENABLE_ST7796S",
                "HAL_ENABLE_STACK_GUARD",
                "HAL_ENABLE_STMPE610",
                "HAL_ENABLE_SWSERIAL",
                "HAL_ENABLE_TCP",
                "HAL_ENABLE_TFT",
                "HAL_ENABLE_THERMOCOUPLE",
                "HAL_ENABLE_TIME",
                "HAL_ENABLE_TLS",
                "HAL_ENABLE_TSC2007",
                "HAL_ENABLE_UART",
                "HAL_ENABLE_UC81XX",
                "HAL_ENABLE_UDP",
                "HAL_ENABLE_WEBSOCKET",
                "HAL_ENABLE_WIFI",
                "HAL_ENABLE_WIREGUARD",
            ],
        )

    def test_selected_board_generation_publishes_phase2_gpio_masks(self) -> None:
        generator = generate_board_config
        targets, boards, capabilities = generator.load_registry(ROOT / "boards")
        with tempfile.TemporaryDirectory(prefix="jh-esp32-phase2-masks-") as text:
            output = Path(text) / "generated"
            generator.generate(
                targets["esp32s3"],
                boards["waveshare-esp32-s3-zero"],
                boards,
                capabilities,
                output,
                [
                    "HAL_ENABLE_APP_TASK1",
                    "HAL_ENABLE_I2C",
                    "HAL_ENABLE_SPI",
                    "HAL_ENABLE_UART",
                ],
            )
            config = (output / "jh_board_config.h").read_text(encoding="utf-8")

        expected_masks = {
            "HAL_TARGET_GPIO_VALID_MASK": "0x0001fffffc3fffff",
            "HAL_TARGET_GPIO_INPUT_ONLY_MASK": "0x0000400000000000",
            "HAL_TARGET_GPIO_ADC_MASK": "0x00000000001ffffe",
            "HAL_BOARD_GPIO_EXPOSED_MASK": "0x000027c00007fffe",
            "HAL_BOARD_GPIO_HARD_RESERVED_MASK": "0x0000003e00180000",
            "HAL_BOARD_GPIO_SOFT_RESERVED_MASK": "0x0000000000200001",
        }
        for name, value in expected_masks.items():
            with self.subTest(name=name):
                self.assertIn(f"#define {name} UINT64_C({value})", config)


class Phase3FixtureSourceTests(unittest.TestCase):
    """The compile-only fixture is judged by its source: it is never run.

    Backend behaviour is covered by test_esp32_backend_lifecycle, which runs
    the ESP32 backends against a fake ESP-IDF.
    """

    def test_compile_fixture_retains_destructive_boot_entry_without_running_it(self) -> None:
        source = (
            ROOT / "tests/fixtures/esp32s3_phase3/link_probe.cpp"
        ).read_text(encoding="utf-8")
        self.assertTrue(source_has_fragment(source, "volatile bool s_run_link_probe;"))
        self.assertTrue(source_has_fragment(source, "if (!s_run_link_probe)"))
        self.assertTrue(source_has_fragment(source, "(void)hal_enter_bootloader();"))


if __name__ == "__main__":
    unittest.main(argv=[sys.argv[0]])
