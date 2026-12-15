#!/usr/bin/env python3
"""Validate exact provenance and licenses in the generated SBOM inventory.

`jh sbom` generates security/sbom.cdx.json and rejects an invalid inventory;
the jh_cli test checks that the tracked SBOM is current and each rejection.
This test checks the facts the tracked SBOM states against their pins.
"""

from __future__ import annotations

import hashlib
import json
import re
import sys
import unittest


from repo_root import repo_root  # noqa: E402

ROOT = repo_root(sys.argv, __file__)
sys.path.insert(0, str(ROOT / "scripts"))
import component_manager  # noqa: E402
from component_manager import JHBASE_PINS, parse_config, supplied_pin  # noqa: E402

PLACEHOLDER = re.compile(r"\{([A-Z][A-Z0-9_]*)\}")
PIN_FIELDS = ("version", "commit", "purl")


def read_json(relative: str) -> dict:
    return json.loads((ROOT / relative).read_text(encoding="utf-8"))


def license_ids(item: dict) -> list[str]:
    return [entry.get("expression") or entry["license"].get("id") or entry["license"]["name"]
            for entry in item["licenses"]]


def inventory_view(item: dict) -> dict:
    """An SBOM component under the inventory keys its entry was written with."""
    properties = {entry["name"]: entry["value"] for entry in item.get("properties", [])}
    references = item.get("externalReferences", [])
    view = {
        "name": item["name"],
        "type": item["type"],
        "scope": item["scope"],
        "version": item["version"],
        "licenses": license_ids(item),
        "purl": item.get("purl", ""),
        "commit": properties.get("jaszczurhal:commit", ""),
        "pin_file": properties.get("jaszczurhal:pin", ""),
        "paths": [entry["url"] for entry in references if entry["type"] == "other"],
        "upstream": next(
            (entry["url"] for entry in references if entry["type"] == "website"), ""
        ),
    }
    ancestors = item.get("pedigree", {}).get("ancestors", [])
    if ancestors:
        view["release"] = {
            "version": ancestors[0]["version"],
            "commit": ancestors[0]["purl"].rsplit("@", 1)[1],
        }
    return view


SBOM = read_json("security/sbom.cdx.json")
RAW_INVENTORY = read_json("security/third_party.json")
INVENTORY_NAMES = {item["name"] for item in RAW_INVENTORY["components"]}
COMPONENTS = {item["name"]: inventory_view(item) for item in SBOM["components"]}


class SbomInventoryTests(unittest.TestCase):
    def test_runtime_components_have_verified_versions_and_licenses(self) -> None:
        project = SBOM["metadata"]["component"]
        self.assertEqual(["LicenseRef-JaszczurHAL-Attribution"], license_ids(project))
        license_files = [entry["url"] for entry in project["externalReferences"]
                         if entry["type"] == "license"]
        self.assertEqual(1, len(license_files))
        self.assertTrue((ROOT / license_files[0]).is_file())

        components = COMPONENTS
        expected = {
            "Semtech SX126x driver":
                "a10c5dfdf89788c6ac805e9fe98889de44175aa2",
            "PubSubClient": "2d228f2f862a95846c65a8518c79f48dfc8f188c",
            "Shared WireGuard/lwIP engine":
                "ba409a040c78bcf86f6c8026ba86c014035b8c63",
            "WireGuard crypto core":
                "ba409a040c78bcf86f6c8026ba86c014035b8c63",
            "SmartTimers": "651b205ab6b6ac64ab08983f2ecf158459c19d16",
        }
        for name, commit in expected.items():
            self.assertEqual(commit, components[name]["commit"])
            self.assertNotIn("unknown", components[name]["version"].lower())
            self.assertTrue(components[name]["licenses"])
        self.assertEqual(
            ["BSD-3-Clause-Clear"],
            components["Semtech SX126x driver"]["licenses"],
        )
        self.assertIn(
            "third_party/LICENSE.SX126X",
            components["Semtech SX126x driver"]["paths"],
        )
        self.assertEqual(
            ["Apache-2.0"], components["Bluedroid SBC codec"]["licenses"]
        )
        self.assertIn(
            "third_party/LICENSE.BLUEDROID-SBC",
            components["Bluedroid SBC codec"]["paths"],
        )
        self.assertEqual(
            "7.26.0", components["PMD Copy/Paste Detector"]["version"]
        )
        self.assertEqual(
            "development", components["PMD Copy/Paste Detector"]["scope"]
        )
        self.assertIn(
            "third_party/jhbase/third_party/pmd_version.conf",
            components["PMD Copy/Paste Detector"]["paths"],
        )

    def test_cyw43_vendor_pin_matches_inventory_and_provenance(self) -> None:
        pin = parse_config(ROOT / "third_party/cyw43_driver_version.conf")
        components = COMPONENTS

        driver = components["cyw43-driver"]
        self.assertEqual(pin["CYW43_DRIVER_REF"], driver["commit"])
        self.assertEqual(pin["CYW43_DRIVER_VERSION"], driver["version"])
        self.assertTrue(driver["purl"].endswith(f"@{pin['CYW43_DRIVER_REF']}"))
        self.assertIn(
            "third_party/cyw43_driver_version.conf", driver["paths"]
        )
        self.assertEqual(
            [
                "LicenseRef-CYW43-GeorgeRobotics-NonCommercial"
                " OR LicenseRef-CYW43-RaspberryPi-Devices"
            ],
            driver["licenses"],
        )

        firmware = components["CYW43xx SoC firmware"]
        self.assertEqual("firmware", firmware["type"])
        self.assertEqual(driver["licenses"], firmware["licenses"])

        shared_bus = components["CYW43 Bluetooth shared-bus port"]
        self.assertEqual(pin["CYW43_SHARED_BUS_REF"], shared_bus["commit"])
        self.assertEqual(
            pin["CYW43_SHARED_BUS_REF"],
            components["Raspberry Pi Pico SDK"]["commit"],
        )

        # The human-readable provenance note must not drift away from the pin.
        upstream_note = (
            ROOT / "src/hal/network/cyw43/UPSTREAM.md"
        ).read_text(encoding="utf-8")
        self.assertIn(pin["CYW43_DRIVER_REF"], upstream_note)
        self.assertIn(pin["CYW43_SHARED_BUS_REF"], upstream_note)

        # test_cyw43_dependency_boundary verifies the checksums themselves; the
        # pin only has to point at a manifest that is actually there.
        self.assertTrue((ROOT / pin["CYW43_DRIVER_MANIFEST"]).is_file())
        self.assertTrue((ROOT / pin["CYW43_DRIVER_DIR"]).is_dir())

    def test_pico_sdk_and_picotool_pins_match_inventory(self) -> None:
        components = COMPONENTS
        for name, conf, prefix, repository in (
            ("Raspberry Pi Pico SDK", "pico_sdk_version.conf", "PICO_SDK", "pico-sdk"),
            ("picotool", "picotool_version.conf", "PICOTOOL", "picotool"),
        ):
            with self.subTest(component=name):
                pin = parse_config(ROOT / "third_party" / conf)
                component = components[name]
                self.assertEqual(pin[f"{prefix}_REF"], component["commit"])
                self.assertEqual(pin[f"{prefix}_VERSION"], component["version"])
                self.assertEqual(
                    f"pkg:github/raspberrypi/{repository}@{pin[f'{prefix}_REF']}",
                    component["purl"],
                )
                self.assertIn(f"third_party/{conf}", component["paths"])

    def test_release_pins_use_cve_scannable_versions(self) -> None:
        components = COMPONENTS
        cases = (
            ("Cppcheck", supplied_pin(ROOT, "cppcheck")[0], "CPPCHECK", "cppcheck",
             "third_party/jhbase/third_party/cppcheck_version.conf"),
            ("PCRE2", parse_config(ROOT / "third_party/pcre2_version.conf"), "PCRE2", "pcre2",
             "third_party/pcre2_version.conf"),
        )
        for name, pin, prefix, package, pin_file in cases:
            with self.subTest(component=name):
                component = components[name]
                self.assertEqual(pin[f"{prefix}_REF"], component["commit"])
                self.assertEqual(pin[f"{prefix}_VERSION"], component["version"])
                # Scanners compare purl versions with release ranges. A commit
                # hash here caused false matches; provenance stays separate.
                self.assertEqual(f"pkg:generic/{package}@{pin[f'{prefix}_VERSION']}",
                                 component["purl"])
                self.assertIn(pin_file, component["paths"])

    def test_jhbase_pin_and_supplied_tool_pins_match_inventory(self) -> None:
        components = COMPONENTS
        pin = parse_config(ROOT / "third_party/jhbase_version.conf")
        jhbase = components["jhbase"]
        self.assertEqual(pin["JHBASE_REF"], jhbase["commit"])
        self.assertEqual(pin["JHBASE_VERSION"], jhbase["version"])
        self.assertEqual(f"pkg:github/jaszczurtd/jhbase@{pin['JHBASE_REF']}", jhbase["purl"])
        self.assertEqual(["LicenseRef-JaszczurHAL-Attribution"], jhbase["licenses"])
        self.assertIn("third_party/jhbase_version.conf", jhbase["paths"])
        # Every tool jhbase pins names that pin file, not a copy, as its provenance.
        names = {
            "utf8proc": "utf8proc",
            "unity": "Unity",
            "pmd": "PMD Copy/Paste Detector",
            "cppcheck": "Cppcheck",
            "riscv-toolchain": "Raspberry Pi RISC-V toolchain",
            "cmake-minimum": "CMake (oldest supported)",
            "ccache": "ccache",
        }
        for component, supplied in JHBASE_PINS.items():
            with self.subTest(component=component):
                paths = components[names[component]]["paths"]
                self.assertIn(f"third_party/jhbase/third_party/{supplied.config}", paths)
                self.assertNotIn(f"third_party/{supplied.config}", paths)

    def test_esp_idf_tool_inventory_matches_the_pinned_tool_snapshot(self) -> None:
        snapshot = read_json("security/esp_idf_tools.json")
        pin = parse_config(ROOT / "third_party/esp_idf_version.conf")
        components = {name: item for name, item in COMPONENTS.items()
                      if name in INVENTORY_NAMES}
        tool_components_by_name = {name: item for name, item in COMPONENTS.items()
                                   if name not in INVENTORY_NAMES}
        tool_components = list(tool_components_by_name.values())

        self.assertEqual(2, snapshot["schemaVersion"])
        self.assertEqual(pin["ESP_IDF_VERSION"], snapshot["espIdf"]["version"])
        self.assertEqual(pin["ESP_IDF_REF"], snapshot["espIdf"]["commit"])
        self.assertEqual(
            pin["ESP_IDF_TARGETS"].split(","), snapshot["espIdf"]["targets"]
        )
        self.assertEqual(pin["ESP_IDF_VERSION"], components["ESP-IDF"]["version"])
        self.assertEqual(pin["ESP_IDF_REF"], components["ESP-IDF"]["commit"])
        self.assertEqual(["Apache-2.0"], components["ESP-IDF"]["licenses"])

        snapshot_tools = snapshot["binaryTools"] + snapshot["pythonTools"]
        snapshot_component_names = {
            item["displayName"] for item in snapshot_tools
        }
        self.assertEqual(snapshot_component_names, set(tool_components_by_name))
        self.assertTrue(snapshot_component_names.isdisjoint(INVENTORY_NAMES))
        self.assertFalse(any(
            "security/esp_idf_tools.json" in component.get("paths", [])
            for component in RAW_INVENTORY["components"]
        ))
        self.assertTrue(
            {item["purl"] for item in tool_components}.isdisjoint(
                component["purl"]
                for component in components.values()
                if component["purl"]
            )
        )
        purl_types = {
            group: snapshot["sbom"][group]["purlType"]
            for group in ("binaryTools", "pythonTools")
        }
        for group in purl_types:
            for tool in snapshot[group]:
                component = tool_components_by_name[tool["displayName"]]
                self.assertEqual("development", component["scope"])
                self.assertEqual(tool["version"], component["version"])
                self.assertEqual([tool["license"]], component["licenses"])
                self.assertEqual(tool["upstream"], component["upstream"])
                self.assertEqual(snapshot["sbom"]["paths"], component["paths"])
                self.assertIn("security/esp_idf_tools.json", component["paths"])
                self.assertEqual(
                    f"pkg:{purl_types[group]}/{tool['name']}@{tool['version']}",
                    component["purl"],
                )

        normalization = snapshot["licenseNormalization"]
        for tool in snapshot["binaryTools"]:
            self.assertEqual(
                tool["license"],
                normalization.get(tool["sourceLicense"], tool["sourceLicense"]),
            )

        tools_json = ROOT / "third_party/esp-idf/tools/tools.json"
        if tools_json.is_file():
            self.assertEqual(
                snapshot["espIdf"]["toolsJsonSha256"],
                hashlib.sha256(tools_json.read_bytes().replace(b"\r\n", b"\n")).hexdigest(),
            )
            live_tools = {
                item["name"]: item
                for item in json.loads(tools_json.read_text(encoding="utf-8"))["tools"]
            }
            for tool in snapshot["binaryTools"]:
                live_tool = live_tools[tool["name"]]
                recommended = {
                    item["name"]
                    for item in live_tool["versions"]
                    if item.get("status") == "recommended"
                }
                self.assertIn(tool["version"], recommended)
                self.assertEqual(tool["sourceLicense"], live_tool["license"])
                self.assertEqual(tool["upstream"], live_tool["info_url"])

            requirements_path = (
                ROOT
                / "third_party/esp-idf"
                / snapshot["espIdf"]["pythonRequirementsPath"]
            )
            direct_requirements = set()
            for line in requirements_path.read_text(encoding="utf-8").splitlines():
                line = line.strip()
                if not line or line.startswith("#"):
                    continue
                name = line.split("[", 1)[0]
                for separator in ("<", ">", "=", "!", "~"):
                    name = name.split(separator, 1)[0]
                direct_requirements.add(name.lower().replace("_", "-"))
            first_party_tools = {
                name
                for name in direct_requirements
                if name == "esptool"
                or name.startswith("esp-")
                or name.startswith("idf-")
                or name in {"pyclang", "freertos-gdb"}
            }
            self.assertEqual(
                first_party_tools,
                {item["name"] for item in snapshot["pythonTools"]},
            )

    def test_generated_sbom_retains_license_file_and_exact_commits(self) -> None:
        sbom = SBOM
        project = sbom["metadata"]["component"]
        self.assertEqual("LicenseRef-JaszczurHAL-Attribution",
                         project["licenses"][0]["license"]["id"])
        self.assertTrue(any(ref["type"] == "license" and ref["url"] == "LICENSE"
                            for ref in project["externalReferences"]))
        pubsub = next(item for item in sbom["components"]
                      if item["name"] == "PubSubClient")
        properties = {item["name"]: item["value"]
                      for item in pubsub["properties"]}
        self.assertEqual("2d228f2f862a95846c65a8518c79f48dfc8f188c",
                         properties["jaszczurhal:commit"])
        components = {item["name"]: item for item in sbom["components"]}
        btstack = components["BTstack"]
        self.assertEqual(
            "LicenseRef-BTstack-NonCommercial OR "
            "LicenseRef-BTstack-RaspberryPi-Products",
            btstack["licenses"][0]["expression"],
        )
        btstack_paths = {
            ref["url"]
            for ref in btstack["externalReferences"]
            if ref["type"] == "other"
        }
        self.assertIn("third_party/LICENSE.BTstack", btstack_paths)
        self.assertIn("src/hal/bluetooth/LICENSE.RP", btstack_paths)
        bluedroid = components["Bluedroid SBC codec"]
        self.assertEqual(
            "Apache-2.0", bluedroid["licenses"][0]["license"]["id"]
        )
        bluedroid_paths = {
            ref["url"]
            for ref in bluedroid["externalReferences"]
            if ref["type"] == "other"
        }
        self.assertIn("third_party/LICENSE.BLUEDROID-SBC", bluedroid_paths)
        xtensa = next(
            item
            for item in sbom["components"]
            if item["name"] == "Espressif Xtensa GCC toolchain"
        )
        self.assertEqual(
            "GPL-3.0-or-later WITH GCC-exception-3.1",
            xtensa["licenses"][0]["expression"],
        )

    def test_cjson_pin_and_release_match_inventory(self) -> None:
        pin = parse_config(ROOT / "third_party/cjson_version.conf")
        cjson = COMPONENTS["cJSON"]
        self.assertEqual(pin["CJSON_REF"], cjson["commit"])
        self.assertEqual(pin["CJSON_VERSION"], cjson["version"])
        # The pin is v1.7.19 plus later fixes; advisories end at v1.7.19.
        self.assertEqual(
            {"version": "1.7.19",
             "commit": "c859b25da02955fef659d658b8f324b5cde87be3"},
            cjson["release"],
        )

    def test_pinned_entries_derive_from_their_pin_files(self) -> None:
        pinned = [item for item in RAW_INVENTORY["components"] if "pin" in item]
        self.assertGreaterEqual(len(pinned), 20)
        referenced = set()
        for item in pinned:
            with self.subTest(component=item["name"]):
                for field in PIN_FIELDS:
                    if field in item:
                        self.assertRegex(item[field], PLACEHOLDER.pattern)
                pin = item["pin"]
                referenced.add(pin.get("file") or f"component:{pin['component']}")
                expanded = COMPONENTS[item["name"]]
                self.assertTrue(expanded["pin_file"])
                for field in PIN_FIELDS:
                    self.assertFalse(PLACEHOLDER.search(expanded[field]), field)
                if "commit" in item:
                    self.assertRegex(expanded["commit"], r"^[0-9a-f]{40}$")
        # Every managed component's pin is the source of at least one entry.
        for name, spec in component_manager.GIT_COMPONENTS.items():
            expected = f"component:{name}" if name in JHBASE_PINS else f"third_party/{spec.config}"
            self.assertIn(expected, referenced, name)
        for name in JHBASE_PINS:
            self.assertIn(f"component:{name}", referenced, name)
        self.assertIn("third_party/picotool_version.conf", referenced)
        # The SBOM names the pin file an entry was read from, repository-relative.
        unity = COMPONENTS["Unity"]
        self.assertEqual("third_party/jhbase/third_party/unity_version.conf", unity["pin_file"])
        self.assertEqual(parse_config(supplied_pin(ROOT, "unity")[1])["UNITY_REF"], unity["commit"])

    def test_release_becomes_the_sbom_pedigree(self) -> None:
        # The pinned commit stays the purl; the release it descends from is
        # the ancestor advisories are matched against.
        cjson = next(item for item in SBOM["components"] if item["name"] == "cJSON")
        raw = next(item for item in RAW_INVENTORY["components"] if item["name"] == "cJSON")
        commit = COMPONENTS["cJSON"]["commit"]
        self.assertEqual(f"pkg:github/DaveGamble/cJSON@{commit}", cjson["purl"])
        self.assertEqual(
            [{"type": "library", "name": "cJSON", "version": raw["release"]["version"],
              "purl": f"pkg:github/DaveGamble/cJSON@{raw['release']['commit']}"}],
            cjson["pedigree"]["ancestors"],
        )
        released = {item["name"] for item in RAW_INVENTORY["components"] if "release" in item}
        self.assertEqual(
            released,
            {item["name"] for item in SBOM["components"] if "pedigree" in item},
        )

if __name__ == "__main__":
    unittest.main(argv=[sys.argv[0]])
