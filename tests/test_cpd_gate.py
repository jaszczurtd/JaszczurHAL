#!/usr/bin/env python3
"""Validate the PMD CPD source scope and zero-exception blocking policy."""

from __future__ import annotations

import importlib.util
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock


from repo_root import repo_root  # noqa: E402

ROOT = repo_root(sys.argv, __file__)
MODULE_PATH = ROOT / "scripts/run_cpd.py"
SPEC = importlib.util.spec_from_file_location("jh_run_cpd", MODULE_PATH)
assert SPEC and SPEC.loader
cpd = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = cpd
SPEC.loader.exec_module(cpd)


class CpdGateTests(unittest.TestCase):
    def test_source_scope_excludes_nested_build_artifacts(self) -> None:
        with tempfile.TemporaryDirectory(prefix="jh-cpd-scope-") as text:
            repo = Path(text)
            owned = repo / "tests/fixture/app.c"
            generated = repo / "tests/fixture/.build/CMakeCCompilerId.c"
            owned.parent.mkdir(parents=True)
            generated.parent.mkdir(parents=True)
            owned.write_text("int app(void) { return 0; }\n", encoding="utf-8")
            generated.write_text(
                "int generated(void) { return 0; }\n", encoding="utf-8"
            )

            sources = {
                path.relative_to(repo).as_posix()
                for path in cpd.collect_sources(
                    repo, ("tests",), production=False
                )
            }

        self.assertEqual({"tests/fixture/app.c"}, sources)

    def test_source_scope_never_reads_hardware_fixtures(self) -> None:
        with tempfile.TemporaryDirectory(prefix="jh-cpd-hardware-") as text:
            repo = Path(text)
            owned = repo / "tests/fixture/app.c"
            device = repo / "tests/hardware/board_check/app.c"
            for path in (owned, device):
                path.parent.mkdir(parents=True)
                path.write_text("int app(void) { return 0; }\n", encoding="utf-8")

            sources = {
                path.relative_to(repo).as_posix()
                for path in cpd.collect_sources(
                    repo, ("tests",), production=False
                )
            }

        self.assertEqual({"tests/fixture/app.c"}, sources)

    def test_owned_scope_includes_backends_and_excludes_vendored_sources(self) -> None:
        sources = {
            path.relative_to(ROOT).as_posix()
            for path in cpd.collect_sources(ROOT, ("src",), production=True)
        }
        for expected in (
            "src/hal/impl/.mock/hal_i2c.cpp",
            "src/hal/impl/.mock/hal_littlefs.cpp",
            "src/hal/impl/.mock/hal_wireguard.cpp",
            "src/hal/impl/rp2040/hal_time.cpp",
            "src/hal/impl/rp2040/hal_eeprom.cpp",
            "src/hal/impl/rp2040/hal_littlefs.cpp",
            "src/hal/impl/rp2040/hal_i2c.cpp",
            "src/hal/impl/rp2040/hal_can.cpp",
            "src/hal/impl/stm32g474/hal_time.cpp",
            "src/hal/impl/stm32g474/hal_eeprom.cpp",
            "src/hal/impl/stm32g474/hal_littlefs.cpp",
            "src/hal/impl/stm32g474/hal_i2c.cpp",
            "src/hal/impl/stm32g474/hal_can.cpp",
            "src/hal/storage/hal_littlefs.cpp",
            "src/hal/storage/jh_littlefs_lfs_provider.cpp",
            "src/hal/network/wireguard/hal_wireguard.cpp",
        ):
            self.assertIn(expected, sources)
        for excluded in (
            "src/utils/unity.c",
            "src/hal/network/wireguard/core/wireguard.c",
        ):
            self.assertNotIn(excluded, sources)

    def test_scripts_python_scope_contains_only_owned_python_files(self) -> None:
        with tempfile.TemporaryDirectory(prefix="jh-cpd-python-scope-") as text:
            repo = Path(text)
            owned = repo / "scripts/tool.py"
            shell = repo / "scripts/tool.sh"
            generated = repo / "scripts/.build/generated.py"
            owned.parent.mkdir(parents=True)
            generated.parent.mkdir(parents=True)
            owned.write_text("print('owned')\n", encoding="utf-8")
            shell.write_text("echo shell\n", encoding="utf-8")
            generated.write_text("print('generated')\n", encoding="utf-8")

            sources = {
                path.relative_to(repo).as_posix()
                for path in cpd.collect_sources(
                    repo,
                    ("scripts",),
                    production=False,
                    extensions=cpd.PYTHON_SOURCE_EXTENSIONS,
                )
            }

        self.assertEqual({"scripts/tool.py"}, sources)

    def test_every_reported_group_is_blocking_without_a_baseline(self) -> None:
        self.assertEqual(100, cpd.MINIMUM_TOKENS)
        self.assertEqual(50, cpd.SCRIPTS_PYTHON_MINIMUM_TOKENS)
        help_text = cpd.build_parser().format_help()
        self.assertIn("--minimum-tokens", help_text)
        self.assertNotIn("baseline", help_text.lower())
        self.assertFalse((ROOT / "tests/cpd-production-baseline.json").exists())

    def test_duplicate_coverage_unions_overlapping_ranges_per_component(self) -> None:
        report = cpd.CpdReport(
            [
                cpd.Duplication(
                    100,
                    (
                        cpd.Occurrence(
                            "src/hal/impl/.mock/a.cpp", 1, 0, 99
                        ),
                        cpd.Occurrence(
                            "src/hal/impl/rp2040/a.cpp", 1, 1000, 1099
                        ),
                    ),
                ),
                cpd.Duplication(
                    50,
                    (
                        cpd.Occurrence(
                            "src/hal/impl/.mock/a.cpp", 10, 50, 99
                        ),
                        cpd.Occurrence(
                            "src/hal/time/a.cpp", 1, 2000, 2049
                        ),
                    ),
                ),
            ],
            {
                "src/hal/impl/.mock/a.cpp": 200,
                "src/hal/impl/rp2040/a.cpp": 400,
                "src/hal/time/a.cpp": 100,
                "src/utils/a.cpp": 100,
            },
        )
        coverage = {item.scope: item for item in cpd.duplicate_coverage(report)}
        self.assertEqual(100, coverage["mock"].duplicated_tokens)
        self.assertEqual(100, coverage["rp2040"].duplicated_tokens)
        self.assertEqual(50, coverage["portable-hal"].duplicated_tokens)
        self.assertEqual(0, coverage["portable-other"].duplicated_tokens)
        self.assertEqual(250, coverage["global"].duplicated_tokens)
        self.assertEqual(800, coverage["global"].total_tokens)
        self.assertAlmostEqual(31.25, coverage["global"].percentage)

    def test_scripts_and_host_tools_have_distinct_coverage_scopes(self) -> None:
        report = cpd.CpdReport(
            [],
            {"scripts/tool.py": 75, "tools/jh/json/reader.c": 25},
        )
        coverage = {item.scope: item for item in cpd.duplicate_coverage(report)}
        self.assertEqual(75, coverage["scripts-python"].total_tokens)
        self.assertEqual(25, coverage["tools"].total_tokens)
        self.assertEqual(100, coverage["global"].total_tokens)

    def test_main_scans_the_host_tools_and_python_scripts(self) -> None:
        empty_report = cpd.CpdReport([], {})
        with tempfile.TemporaryDirectory(prefix="jh-cpd-main-") as text:
            with (
                mock.patch.object(cpd, "resolve_pmd", return_value=Path("pmd")),
                mock.patch.object(
                    cpd, "run_scan", return_value=empty_report
                ) as run_scan,
                mock.patch.object(
                    sys,
                    "argv",
                    [
                        "run_cpd.py",
                        "--repo-root",
                        str(ROOT),
                        "--output-dir",
                        text,
                    ],
                ),
            ):
                result = cpd.main()

        self.assertEqual(0, result)
        scans = [
            (call.args[3], call.args[4], call.args[6])
            for call in run_scan.call_args_list
        ]
        self.assertEqual(
            [
                ("production", "cpp", 100),
                ("tests_examples", "cpp", 100),
                ("scripts_python", "python", 50),
            ],
            scans,
        )
        script_sources = run_scan.call_args_list[2].args[5]
        self.assertTrue(script_sources)
        self.assertTrue(all(path.suffix == ".py" for path in script_sources))
        # The jh CLI is owned code: its implementation with the library, its
        # tests with the other tests.
        production, tests = (
            {path.relative_to(ROOT).as_posix() for path in call.args[5]}
            for call in run_scan.call_args_list[:2]
        )
        self.assertIn("tools/jh/json/jh_json_file.c", production)
        self.assertIn("tools/jh/src/main.c", production)
        self.assertFalse(
            any(path.startswith("tools/jh/tests/") for path in production)
        )
        self.assertIn("tools/jh/tests/c_layer_consumer.c", tests)

    def test_main_uses_policy_from_requested_checkout(self) -> None:
        with tempfile.TemporaryDirectory(prefix="jh-cpd-policy-") as directory:
            root = Path(directory)
            policy_path = root / "config/tooling/cpd.json"
            policy_path.parent.mkdir(parents=True)
            policy = json.loads((ROOT / "config/tooling/cpd.json").read_text(
                encoding="utf-8"
            ))
            policy.update(minimumTokens={"cpp": 109, "python": 53})
            policy["excludedPathParts"].append("temporary")
            policy["extensions"]["cpp"] = [".C"]
            policy_path.write_text(json.dumps(policy), encoding="utf-8")
            for name in ("src/main.c", "src/temporary/generated.c", "tools/jh/tests/test.c",
                         "tests/test.c", "examples/example.c", "scripts/tool.py"):
                path = root / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.touch()
            with (
                mock.patch.object(cpd, "resolve_pmd", return_value=Path("pmd")),
                mock.patch.object(cpd, "run_scan", return_value=cpd.CpdReport([], {}))
                as run_scan,
                mock.patch.object(sys, "argv", ["run_cpd.py", "--repo-root",
                                               directory, "--output-dir", directory]),
            ):
                self.assertEqual(0, cpd.main())
            self.assertEqual([109, 109, 53], [call.args[6] for call in run_scan.call_args_list])
            self.assertEqual([root.resolve() / "src/main.c"], run_scan.call_args_list[0].args[5])

            del policy["coverage"]
            policy_path.write_text(json.dumps(policy), encoding="utf-8")
            with (
                mock.patch.object(cpd, "run_scan") as run_scan,
                mock.patch.object(sys, "argv", ["run_cpd.py", "--repo-root", directory]),
            ):
                self.assertEqual(2, cpd.main())
            run_scan.assert_not_called()


if __name__ == "__main__":
    unittest.main(argv=[sys.argv[0]])
