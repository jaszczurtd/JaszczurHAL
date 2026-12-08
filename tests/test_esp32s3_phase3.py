#!/usr/bin/env python3
"""Host-side contracts for the complete ESP32-S3 Phase 3 build graph."""

from __future__ import annotations

import json
from pathlib import Path
import re
import sys
import unittest

from source_assertions import source_fragment_position, source_has_fragment, source_section


from repo_root import repo_root  # noqa: E402

ROOT = repo_root(sys.argv, __file__)
SCRIPTS = ROOT / "scripts"
sys.path.insert(0, str(SCRIPTS))


import generate_board_config  # noqa: E402


class Phase3RegistryAndBuildTests(unittest.TestCase):
    def test_target_registry_preserves_sorted_allowlist(self) -> None:
        target_path = ROOT / "boards" / "targets" / "esp32s3.json"
        target = json.loads(target_path.read_text(encoding="utf-8"))
        supported = set(target["supportedFeatures"])
        self.assertEqual(target["supportedFeatures"], sorted(supported))
        targets, _, _ = generate_board_config.load_registry(ROOT / "boards")
        self.assertEqual(targets["esp32s3"], target)

    def test_bearssl_component_registers_sources(self) -> None:
        component = (
            ROOT / "cmake/esp-idf/components/jh_bearssl/CMakeLists.txt"
        ).read_text(encoding="utf-8")
        self.assertTrue(source_has_fragment(component, "jh_bearssl_source_manifest"))
        self.assertTrue(source_has_fragment(component, "idf_component_register"))

    def test_ota_mutex_allocation_failure_is_fail_closed(self) -> None:
        source = (ROOT / "src/hal/impl/esp32/hal_ota.cpp").read_text(
            encoding="utf-8"
        )
        self.assertFalse(
            source_has_fragment(source, "(void)jh_hal_mutex_create_once(&s_ota.mutex)")
        )
        self.assertRegex(
            source,
            re.compile(
                r"bool ensure_mutex\(\)\s*\{\s*return "
                r"jh_hal_mutex_create_once\(&s_ota\.mutex\) != nullptr;",
                re.MULTILINE,
            ),
        )
        guarded_returns = {
            "bool hal_ota_set_port(uint16_t port)": "return false;",
            "bool hal_ota_set_hostname(const char *hostname)": "return false;",
            "bool hal_ota_set_password(const char *password)": "return false;",
            "bool hal_ota_on_start(hal_ota_on_start_callback_t callback, void *user)": "return false;",
            "bool hal_ota_on_end(hal_ota_on_end_callback_t callback, void *user)": "return false;",
            "bool hal_ota_on_progress(hal_ota_on_progress_callback_t callback, void *user)": "return false;",
            "bool hal_ota_on_error(hal_ota_on_error_callback_t callback, void *user)": "return false;",
            "bool hal_ota_begin(void)": "return false;",
            "void hal_ota_handle(void)": "return;",
            "bool hal_ota_is_started(void)": "return false;",
            "hal_status_t hal_ota_confirm_boot_ex(void)": "return HAL_ENOMEM;",
            "hal_status_t hal_ota_get_boot_info_ex(hal_ota_boot_info_t *out_info)": "return HAL_ENOMEM;",
        }
        for signature, failure_return in guarded_returns.items():
            function = source[source_fragment_position(source, signature) :]
            guard = source_fragment_position(function, "if (!ensure_mutex())")
            self.assertTrue(
                source_has_fragment(function[guard : guard + 100], failure_return),
                signature,
            )

    def test_stack_guard_uses_sdkconfig(self) -> None:
        stack_guard = (
            ROOT / "src/hal/impl/esp32/hal_system.cpp"
        ).read_text(encoding="utf-8")
        self.assertTrue(
            source_has_fragment(stack_guard, "CONFIG_FREERTOS_CHECK_STACKOVERFLOW_CANARY")
        )
        self.assertTrue(
            source_has_fragment(stack_guard, "CONFIG_FREERTOS_WATCHPOINT_END_OF_STACK")
        )

    def test_default_timer_handle_has_release_acquire_publication(self) -> None:
        timer_backend = (
            ROOT / "src/hal/impl/esp32/hal_timer.cpp"
        ).read_text(encoding="utf-8")
        self.assertTrue(
            source_has_fragment(
                timer_backend,
                "HAL_ATOMIC_LOAD(&s_default_pool.timer, HAL_ATOMIC_ACQUIRE)",
            )
        )
        self.assertTrue(
            source_has_fragment(
                timer_backend,
                "HAL_ATOMIC_STORE(&pool.timer, timer, HAL_ATOMIC_RELEASE)",
            )
        )

    def test_managed_timer_cross_context_fields_use_atomic_helpers(self) -> None:
        managed_timer = (
            ROOT / "src/hal/timers/hal_timer_ext.cpp"
        ).read_text(encoding="utf-8")
        cross_context_access = re.compile(
            r"\b(?:t|timer)->(?:state|alarm_id|next_fire_us|period_us)\b"
        )
        for line_number, line in enumerate(managed_timer.splitlines(), start=1):
            if cross_context_access.search(line):
                self.assertIn("HAL_ATOMIC_", line, f"non-atomic access at {line_number}")

    def test_phase3_mutex_allocation_is_never_ignored(self) -> None:
        sources = (
            "src/hal/network/hal_wifi.cpp",
            "src/hal/network/hal_tcp.cpp",
            "src/hal/network/hal_udp.cpp",
            "src/hal/network/tls/hal_tls.cpp",
            "src/hal/network/mqtt/hal_mqtt.cpp",
            "src/hal/network/wireguard/hal_wireguard_provider.cpp",
            "src/hal/network/adapters/bsd/hal_bsd_sockets.cpp",
            "src/hal/time/hal_time_ntp.cpp",
            "src/hal/impl/esp32/esp32_network_backend.cpp",
            "src/hal/network/native_sockets/jh_native_sockets.cpp",
        )
        for relative in sources:
            source = (ROOT / relative).read_text(encoding="utf-8")
            self.assertFalse(
                source_has_fragment(source, "(void)jh_hal_mutex_create_once"), relative
            )
            self.assertTrue(source_has_fragment(source, "HAL_ENOMEM"), relative)

    def test_rp_timer_uses_stable_dispatch_before_managed_callback(self) -> None:
        source = (ROOT / "src/hal/impl/rp2040/hal_timer.cpp").read_text(
            encoding="utf-8"
        )
        self.assertTrue(source_has_fragment(source, "timer_dispatch_callback"))
        self.assertTrue(source_has_fragment(source, "cancelled_id"))
        self.assertTrue(source_has_fragment(source, "entry->firing"))
        self.assertTrue(source_has_fragment(source, "__get_current_exception() == 0u"))

    def test_rp_timer_reused_id_cannot_match_stale_cancellation(self) -> None:
        source = (ROOT / "src/hal/impl/rp2040/hal_timer.cpp").read_text(
            encoding="utf-8"
        )
        add_alarm = source_section(
            source,
            "hal_timer_pool_add_alarm_us_ex(",
            "bool hal_timer_pool_cancel_alarm(",
        )
        publish_begin = source_fragment_position(
            add_alarm, "HAL_ATOMIC_ADD_FETCH(&dispatch->publishing"
        )
        sdk_add = source_fragment_position(add_alarm, "alarm_pool_add_alarm_in_us(")
        clear_cancellation = source_fragment_position(
            add_alarm, "HAL_ATOMIC_STORE(&entry.cancelled_id, HAL_ALARM_INVALID"
        )
        publish_id = source_fragment_position(
            add_alarm, "HAL_ATOMIC_STORE(&entry.active_id"
        )
        publish_end = source_fragment_position(
            add_alarm, "HAL_ATOMIC_SUB_FETCH(&dispatch->publishing", publish_id
        )
        self.assertLess(publish_begin, sdk_add)
        self.assertLess(sdk_add, clear_cancellation)
        self.assertLess(clear_cancellation, publish_id)
        self.assertLess(publish_id, publish_end)

        callback = source_section(
            source,
            "static int64_t HAL_RAM_FUNC(timer_dispatch_callback)(",
            "static inline void timer_store_result(",
        )
        self.assertTrue(
            source_has_fragment(callback, "HAL_ATOMIC_LOAD(&dispatch->publishing")
        )
        self.assertTrue(source_has_fragment(callback, "publishing != 0u ||"))

    def test_wifi_underlay_transition_is_transactional(self) -> None:
        facade = (ROOT / "src/hal/network/hal_wifi.cpp").read_text(
            encoding="utf-8"
        )
        self.assertTrue(source_has_fragment(facade, "quiesce_persistent_services"))
        self.assertRegex(
            facade,
            re.compile(
                r"const hal_status_t status = ops->set_mode\(mode\);\s*"
                r"if \(status == HAL_OK && mode == HAL_WIFI_MODE_OFF\) \{\s*"
                r"reset_transport_handles\(\);",
                re.MULTILINE,
            ),
        )

        backend = (
            ROOT / "src/hal/impl/esp32/esp32_network_backend.cpp"
        ).read_text(encoding="utf-8")
        attach = source_fragment_position(
            backend, "esp_netif_attach_wifi_station(s_station_netif)"
        )
        published = source_fragment_position(
            backend, "s_station_attached = true", attach
        )
        self.assertLess(attach, published)


if __name__ == "__main__":
    unittest.main(argv=[sys.argv[0]])
