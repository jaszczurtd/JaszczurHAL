#!/usr/bin/env python3
"""Generate the VS Code files of the JaszczurHAL examples and build them.

Each directory under examples/ is an ordinary JaszczurHAL project: its
hal_project_config.h declares targets, features and variants, and its
checked-in .vscode/jaszczurhal.project.json holds the tooling metadata. This
script keeps the derived VS Code files in sync with those two and builds every
configuration through jh example build.
"""

from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import signal
import subprocess
import sys
from typing import Any

from vscode_task_config import write_text_lf
from compiler_cache import compiler_cache_environment


REPO_ROOT = Path(__file__).resolve().parents[1]
EXAMPLES_DIR = REPO_ROOT / "examples"
REFERENCE_VSCODE_DIR = REPO_ROOT / "vscode" / "examples"
MANIFEST = Path(".vscode") / "jaszczurhal.project.json"
BUILD_TARGETS = ["rp2040", "rp2350-arm", "rp2350-riscv", "stm32g474", "esp32s3"]
# How long jh gets to stop after a second Ctrl+C before it is killed.
STOP_GRACE_SECONDS = 3


def json_text(data: Any) -> str:
    return json.dumps(data, indent=4, ensure_ascii=False) + "\n"


def workflow() -> Any:
    if str(REPO_ROOT) not in sys.path:
        sys.path.insert(0, str(REPO_ROOT))
    from vscode.runtime import jh_vscode

    return jh_vscode


def target_registry() -> dict[str, dict[str, Any]]:
    from board_registry import tooling_target_registry

    return tooling_target_registry(REPO_ROOT)


def example_dirs() -> list[Path]:
    """Every example project: each directory directly under examples/."""
    return sorted(path for path in EXAMPLES_DIR.iterdir() if path.is_dir())


def read_manifest(example_dir: Path) -> dict[str, Any]:
    path = example_dir / MANIFEST
    try:
        document = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as error:
        raise ValueError(f"{path}: {error}") from error
    if not isinstance(document, dict):
        raise ValueError(f"{path}: the manifest must be an object")
    return document


def manifest_selection(example_dir: Path, manifest: dict[str, Any]) -> tuple[str, str, str | None]:
    """Target, board and assembly the generated files use: the manifest's
    target and board, or with device_tree.json the assembly the manifest
    selects (the first one when it selects none). Local state never counts."""
    if not (example_dir / "device_tree.json").is_file():
        return str(manifest["target"]), str(manifest["board"]), None
    import device_tree_project

    items = device_tree_project.assemblies(example_dir)
    chosen = manifest.get("assembly") or items[0]["name"]
    item = next((item for item in items if item["name"] == chosen), None)
    if item is None:
        raise ValueError(f"{example_dir / MANIFEST}: unknown assembly {chosen!r}")
    return item["target"], item["board"], item["name"]


def settings_for(example_dir: Path, manifest: dict[str, Any]) -> dict[str, Any]:
    from vscode_task_config import (
        cmake_tools_configure_settings,
        project_view_settings,
        vscode_entry_settings,
    )

    name = example_dir.name
    module = str(manifest["module"])
    target, board, assembly = manifest_selection(example_dir, manifest)
    build_dir = f"${{workspaceFolder}}/../../.build/examples/{name}"
    # A device tree example publishes into <buildDir>/<target>/<assembly>.
    output_dir = f"{build_dir}/{target}/{assembly}" if assembly else build_dir
    return {
        "jaszczurhal.buildDir": build_dir,
        "jaszczurhal.verbose": False,
        "jaszczurhal.root": "../..",
        **vscode_entry_settings("../../vscode/entry/jh-vscode"),
        # As in a project outside the library, IntelliSense follows the
        # database of the last refresh, base or variant: a CMake Tools
        # provider would serve its own base configure instead.
        **project_view_settings(f"{output_dir}/compile_commands.json"),
        "cmake.sourceDirectory": "${workspaceFolder}/../../cmake/jh_firmware_project",
        "cmake.buildDirectory": f"{build_dir}/cmake-tools/{target}-{assembly or board}",
        "cmake.generator": "Ninja",
        "cmake.configureSettings": cmake_tools_configure_settings(
            target_registry(),
            target=target,
            board=board,
            module=module,
            jh_root_ref="${workspaceFolder}/../..",
            build_ref=build_dir,
            project_cache=dict(manifest["cmake"]["cache"]),
            assembly=assembly,
        ),
    }


def tasks_for(
    target: str, board: str, project_dir: Path | None, assembly: str | None = None
) -> dict[str, Any]:
    from vscode_task_config import project_tasks_document

    return project_tasks_document(
        target_registry(), target, board, project_dir=project_dir,
        selected_assembly=assembly,
    )


def launch_for(example_dir: Path, manifest: dict[str, Any]) -> dict[str, Any]:
    """Debug profiles of an example, as sync-board-picker writes them: one
    per debugged assembly and variant with device_tree.json, else one per
    target for the board's ELF."""
    from vscode_task_config import (
        assembly_debug_builds,
        assembly_launch_document,
        cortex_debug_launch_document,
        vscode_launch_executable,
    )

    if (example_dir / "device_tree.json").is_file():
        return assembly_launch_document(
            manifest, assembly_debug_builds(example_dir),
            workspace_dir=example_dir, jh_root=REPO_ROOT,
            default_assembly=manifest_selection(example_dir, manifest)[2],
        )
    return cortex_debug_launch_document(
        vscode_launch_executable(manifest, workspace_dir=example_dir, jh_root=REPO_ROOT)
    )


def extensions_for() -> dict[str, Any]:
    from vscode_task_config import extensions_recommendations

    return extensions_recommendations()


def keybindings_for() -> list[dict[str, str]]:
    from vscode_task_config import keybindings_reference

    return keybindings_reference()


def reference_settings() -> dict[str, Any]:
    from vscode_task_config import (
        cmake_tools_configure_settings,
        project_view_settings,
        vscode_entry_settings,
    )

    jh_root = "${workspaceFolder}/../../JaszczurHAL"
    return {
        "jaszczurhal.root": "../../JaszczurHAL",
        **vscode_entry_settings(
            "../../JaszczurHAL/vscode/entry/jh-vscode"
        ),
        "jaszczurhal.buildDir": "${workspaceFolder}/.build",
        "jaszczurhal.verbose": False,
        **project_view_settings(
            "${workspaceFolder}/.build/compile_commands.json"
        ),
        "cmake.sourceDirectory": (
            "${workspaceFolder}/../../JaszczurHAL/cmake/jh_firmware_project"
        ),
        "cmake.buildDirectory": "${workspaceFolder}/.build/cmake-tools/rp2040-pico",
        "cmake.generator": "Ninja",
        "cmake.configureSettings": cmake_tools_configure_settings(
            target_registry(),
            target="rp2040",
            board="pico",
            module="firmware",
            jh_root_ref=jh_root,
            project_cache={
                "JH_PROJECT_DIR": "${project}",
                "JH_MODULE_NAME": "firmware",
            },
        ),
    }


def reference_template_files() -> dict[str, Any]:
    from vscode_task_config import cortex_debug_launch_document

    return {
        "settings.json": reference_settings(),
        "tasks.json": tasks_for("rp2040", "pico", None),
        "launch.json": cortex_debug_launch_document(
            "${workspaceFolder}/.build/firmware.elf"
        ),
        "extensions.json": extensions_for(),
        "keybindings.reference.json": keybindings_for(),
    }


def example_vscode_files(example_dir: Path) -> dict[str, Any]:
    """VS Code files derived from the example's manifest and header; the
    manifest itself is written by hand."""
    manifest = read_manifest(example_dir)
    findings = workflow().manifest_configuration_findings(
        example_dir / MANIFEST, str(example_dir / MANIFEST)
    )
    if findings:
        raise ValueError("\n".join(findings))
    from vscode_task_config import native_vscode_files

    documents = native_vscode_files(example_dir, module="", templates_only=True)
    return {
        "settings.json": settings_for(example_dir, manifest),
        "tasks.json": documents["tasks.json"],
        "launch.json": documents["launch.json"],
        "keybindings.reference.json": keybindings_for(),
        "extensions.json": extensions_for(),
    }


def reference_files() -> dict[Path, Any]:
    return {
        REFERENCE_VSCODE_DIR / name: data
        for name, data in reference_template_files().items()
    }


def example_files() -> dict[Path, Any]:
    files = {}
    for example_dir in example_dirs():
        for name, data in example_vscode_files(example_dir).items():
            files[example_dir / ".vscode" / name] = data
    return files


def drift(files: dict[Path, Any]) -> list[str]:
    return [
        path.relative_to(REPO_ROOT).as_posix()
        for path, data in files.items()
        if (path.read_text(encoding="utf-8") if path.is_file() else "")
        != json_text(data)
    ]


def write_files(files: dict[Path, Any]) -> None:
    for path, data in files.items():
        path.parent.mkdir(exist_ok=True)
        write_text_lf(path, json_text(data))


def sync_generated_files(*, check: bool) -> int:
    # jh renders the example tasks and debug profiles from the templates in
    # vscode/examples, so generate writes those first. A check compares the
    # examples only when the templates are current; otherwise the templates
    # are the drift, and the examples follow them in the next generate.
    try:
        templates = reference_files()
        mismatches = drift(templates) if check else []
        if not check:
            write_files(templates)
        examples = {} if mismatches else example_files()
    except ValueError as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    if check:
        mismatches += drift(examples)
        if mismatches:
            print(
                "error: generated VS Code file drift: " + ", ".join(mismatches),
                file=sys.stderr,
            )
            print("Run: scripts/examples_dispatcher.py generate", file=sys.stderr)
            return 1
        return 0
    write_files(examples)
    print(f"generated {len(templates) + len(examples)} VS Code files", flush=True)
    return 0


def native_example_list(
    jh: str, environment: dict[str, str] | None, *options: str
) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [jh, "example", "list", "--root", str(REPO_ROOT), "--input-root", str(EXAMPLES_DIR),
         *options],
        stdout=subprocess.PIPE, encoding="utf-8", env=environment, check=False,
    )


def selected_example_dirs(names: list[str]) -> list[Path]:
    if names:
        return [EXAMPLES_DIR / name for name in names]
    return example_dirs()


def wait_for_examples(process: subprocess.Popen) -> int:
    if process.stdout is not None:
        for line in process.stdout:
            print(line, end="", flush=True)
    return process.wait()


def interrupt_examples(process: subprocess.Popen, windows: bool) -> None:
    """Ctrl+C: jh cancels its compilers and reaps their process groups. A
    second Ctrl+C ends a jh that does not finish: on Windows a console break
    reaches its process group, on POSIX it shares the terminal's foreground
    group, which already got the interrupt, so it gets SIGTERM; after
    STOP_GRACE_SECONDS it is killed."""
    process.send_signal(signal.CTRL_BREAK_EVENT if windows else signal.SIGINT)
    try:
        wait_for_examples(process)
        return
    except KeyboardInterrupt:
        pass
    process.send_signal(signal.CTRL_BREAK_EVENT if windows else signal.SIGTERM)
    try:
        process.wait(timeout=STOP_GRACE_SECONDS)
    except (subprocess.TimeoutExpired, KeyboardInterrupt):
        process.kill()
        process.wait()


def build(args: argparse.Namespace) -> int:
    import project_config

    try:
        runtime = workflow()
        environment = runtime.cmake_process_environment()
        executable = project_config.jh_executable(runtime.cmake_program({}), environment)
        command = [executable, "example", "build", "--root", str(REPO_ROOT),
                   "--input-root", str(EXAMPLES_DIR), "--target", args.target,
                   "--jobs", str(max(1, args.jobs or 1)), "--python", sys.executable]
        for name in args.example or []:
            command.extend(("--example", name))
        if args.verbose:
            command.append("--verbose")
        cache = (compiler_cache_environment(REPO_ROOT, args.target, environment)
                 if args.compiler_cache else None)
        if cache:
            environment = cache[1]
        capture = sys.stdout is not sys.__stdout__
        windows = os.name == "nt"
        with subprocess.Popen(
            command, cwd=REPO_ROOT, env=environment,
            stdout=subprocess.PIPE if capture else None,
            encoding="utf-8" if capture else None,
            creationflags=subprocess.CREATE_NEW_PROCESS_GROUP if windows else 0,
        ) as process:
            try:
                status = wait_for_examples(process)
            except KeyboardInterrupt:
                interrupt_examples(process, windows)
                return 130
        if status == 130 or status == -signal.SIGINT:
            return 130
        if cache:
            statistics = subprocess.run([str(cache[0]), "--show-log-stats"],
                                        env=environment, check=False)
            if statistics.returncode:
                print("error: cannot read compiler cache statistics", file=sys.stderr)
                return 1
    except (OSError, ValueError, RuntimeError, project_config.ProjectConfigError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    return status


def list_examples() -> int:
    import project_config

    try:
        runtime = workflow()
        environment = runtime.cmake_process_environment()
        jh = project_config.jh_executable(runtime.cmake_program({}), environment)
        result = native_example_list(jh, environment)
    except (OSError, project_config.ProjectConfigError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    print(result.stdout, end="")
    return result.returncode


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser(
        "generate",
        help="Write the derived VS Code files of every example and vscode/examples.",
    )
    sub.add_parser(
        "check",
        help="Fail when a derived VS Code file differs from its manifest and header.",
    )
    sub.add_parser("list", help="List every example with its targets and variants.")
    build_parser = sub.add_parser(
        "build", help="Build every configuration of the examples for one target."
    )
    build_parser.add_argument("--target", required=True, choices=BUILD_TARGETS)
    build_parser.add_argument(
        "--example", action="append", help="Build only this example directory name."
    )
    build_parser.add_argument("--jobs", type=int, default=1)
    build_parser.add_argument("--compiler-cache", action="store_true",
                              help="Use the pinned ccache and report this run's cache statistics.")
    build_parser.add_argument("--verbose", action="store_true")
    args = parser.parse_args(argv)

    if args.command == "generate":
        return sync_generated_files(check=False)
    if args.command == "check":
        return sync_generated_files(check=True)
    if args.command == "build":
        return build(args)
    if args.command == "list":
        return list_examples()
    return 1


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
