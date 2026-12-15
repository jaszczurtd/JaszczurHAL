#!/usr/bin/env python3
"""Run the pinned PMD CPD policy over owned C/C++ and Python sources."""

from __future__ import annotations

import argparse
import json
from dataclasses import dataclass
import os
from pathlib import Path
import subprocess
import sys


_POLICY_PATH = Path("config/tooling/cpd.json")
_POLICY = json.loads(
    (Path(__file__).resolve().parents[1] / _POLICY_PATH).read_text(encoding="utf-8")
)
CPP_SOURCE_EXTENSIONS = frozenset(item.lower() for item in _POLICY["extensions"]["cpp"])
PYTHON_SOURCE_EXTENSIONS = frozenset(item.lower() for item in _POLICY["extensions"]["python"])
IGNORED_PATH_PARTS = frozenset(_POLICY["excludedPathParts"])
MINIMUM_TOKENS = _POLICY["minimumTokens"]["cpp"]
SCRIPTS_PYTHON_MINIMUM_TOKENS = _POLICY["minimumTokens"]["python"]
COVERAGE_SCOPE_ORDER = tuple(group["name"] for group in _POLICY["coverage"])
PRODUCTION_ROOTS = tuple(_POLICY["roots"]["production"])
TEST_ROOTS = tuple(_POLICY["roots"]["tests_examples"])
PRODUCTION_EXCLUDED_PREFIXES = tuple(_POLICY["productionExcludedPrefixes"])
PRODUCTION_EXCLUDED_FILES = frozenset(_POLICY["productionExcludedFiles"])
EXCLUDED_PREFIXES = tuple(_POLICY["excludedPrefixes"])


class CpdError(RuntimeError):
    """The CPD tool or its report did not satisfy the gate contract."""


@dataclass(frozen=True)
class Occurrence:
    path: str
    line: int
    begin_token: int
    end_token: int


@dataclass(frozen=True)
class Duplication:
    tokens: int
    occurrences: tuple[Occurrence, ...]


@dataclass
class CpdReport:
    groups: list[Duplication]
    file_tokens: dict[str, int]


@dataclass(frozen=True)
class Coverage:
    scope: str
    total_tokens: int
    duplicated_tokens: int

    @property
    def percentage(self) -> float:
        if self.total_tokens == 0:
            return 0.0
        return 100.0 * self.duplicated_tokens / self.total_tokens


def _relative_text(path: Path, repo_root: Path) -> str:
    try:
        return path.resolve().relative_to(repo_root.resolve()).as_posix()
    except ValueError:
        return path.as_posix()


def collect_sources(
    repo_root: Path,
    roots: tuple[str, ...],
    *,
    production: bool,
    extensions: frozenset[str] = CPP_SOURCE_EXTENSIONS,
    policy: dict = _POLICY,
) -> list[Path]:
    sources: list[Path] = []
    repo_root = repo_root.resolve()
    extensions = frozenset(item.lower() for item in extensions)
    ignored_parts = frozenset(policy["excludedPathParts"])
    excluded_prefixes = tuple(policy["excludedPrefixes"])
    excluded_files = frozenset()
    if production:
        excluded_prefixes += tuple(policy["productionExcludedPrefixes"])
        excluded_files = frozenset(policy["productionExcludedFiles"])
    for root_text in roots:
        root = repo_root / root_text
        if not root.is_dir():
            raise CpdError(f"CPD source root is missing: {root}")
        for path in root.rglob("*"):
            if not path.is_file() or path.suffix.lower() not in extensions:
                continue
            resolved = path.resolve()
            if not resolved.is_relative_to(repo_root):
                continue
            relatives = (path.relative_to(repo_root).as_posix(),
                         resolved.relative_to(repo_root).as_posix())
            if any(relative.startswith(excluded_prefixes)
                   or relative in excluded_files
                   or ignored_parts.intersection(relative.split("/"))
                   for relative in relatives):
                continue
            sources.append(resolved)
    return sorted(set(sources), key=lambda path: _relative_text(path, repo_root))


def resolve_pmd(repo_root: Path, override: str = "") -> Path:
    if override:
        candidate = Path(override).expanduser().resolve()
        if not candidate.is_file():
            raise CpdError(f"PMD executable is missing: {candidate}")
        return candidate
    executable = "pmd.bat" if sys.platform == "win32" else "pmd"
    root = repo_root / "third_party/pmd"
    matches = sorted(path for path in root.rglob(executable) if path.is_file())
    if len(matches) != 1:
        raise CpdError(
            f"Expected one managed {executable} below {root}, found {len(matches)}. "
            "Run scripts/ensure_pmd.sh --force."
        )
    return matches[0].resolve()


def _write_file_list(path: Path, sources: list[Path]) -> None:
    if not sources:
        raise CpdError(f"CPD source list would be empty: {path}")
    path.write_text(
        "".join(f"{source}\n" for source in sources),
        encoding="utf-8",
        newline="\n",
    )


def run_scan(
    pmd: Path,
    repo_root: Path,
    output_dir: Path,
    label: str,
    language: str,
    sources: list[Path],
    minimum_tokens: int,
) -> CpdReport:
    file_list = output_dir / f"{label}_sources.txt"
    report = output_dir / f"{label}_cpd.xml"
    _write_file_list(file_list, sources)
    hal = Path(__file__).resolve().parents[1]
    launcher = (['powershell.exe', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File',
                 str(hal / 'scripts/jh.ps1')]
                if os.name == 'nt' else [str(hal / 'scripts/jh')])
    command = [*launcher, 'cpd', 'scan', '--root', str(repo_root), '--tool', str(pmd),
               '--file', str(file_list), '--output', str(report), '--language', language,
               '--minimum-tokens', str(minimum_tokens), '--json']
    result = subprocess.run(command, cwd=repo_root, check=False, capture_output=True,
                            encoding='utf-8', errors='replace')
    if result.returncode != 0:
        detail = (result.stderr or result.stdout).strip()
        raise CpdError(
            f"PMD CPD failed for {label} with exit code {result.returncode}"
            + (f":\n{detail}" if detail else "")
        )
    scanned = json.loads(result.stdout)
    groups = [
        Duplication(entry['tokens'], tuple(
            Occurrence(item['path'], item['line'], item['beginToken'], item['endToken'])
            for item in entry['occurrences']))
        for entry in scanned['groups']
    ]
    groups.sort(key=lambda group: (-group.tokens,
                                   tuple((item.path, item.line) for item in group.occurrences)))
    return CpdReport(groups, {file['path']: file['tokens'] for file in scanned['files']})


def _coverage_scope(path: str, groups: list[dict]) -> str:
    for group in groups:
        prefix = group.get("prefix")
        excluded = group.get("excludePrefix")
        if prefix and path.startswith(prefix) and not (
            excluded and path.startswith(excluded)
        ):
            return group["name"]
    return next(group["name"] for group in groups if "prefix" not in group)


def _covered_tokens(ranges: list[tuple[int, int]]) -> int:
    if not ranges:
        return 0
    ordered = sorted(ranges)
    begin, end = ordered[0]
    total = 0
    for next_begin, next_end in ordered[1:]:
        if next_begin <= end + 1:
            end = max(end, next_end)
            continue
        total += end - begin + 1
        begin, end = next_begin, next_end
    return total + end - begin + 1


def duplicate_coverage(report: CpdReport, *, policy: dict = _POLICY) -> list[Coverage]:
    ranges_by_file: dict[str, list[tuple[int, int]]] = {}
    for group in report.groups:
        for occurrence in group.occurrences:
            ranges_by_file.setdefault(occurrence.path, []).append(
                (occurrence.begin_token, occurrence.end_token)
            )

    totals = {group["name"]: [0, 0] for group in policy["coverage"]}
    for path, total_tokens in report.file_tokens.items():
        scope = _coverage_scope(path, policy["coverage"])
        totals[scope][0] += total_tokens
        totals[scope][1] += _covered_tokens(ranges_by_file.get(path, []))

    coverage = [
        Coverage(scope, total, duplicated)
        for scope, (total, duplicated) in totals.items()
        if total > 0
    ]
    coverage.append(
        Coverage(
            "global",
            sum(item.total_tokens for item in coverage),
            sum(item.duplicated_tokens for item in coverage),
        )
    )
    return coverage


def _print_group(group: Duplication) -> None:
    locations = " <-> ".join(
        f"{item.path}:{item.line}" for item in group.occurrences
    )
    print(f"  {group.tokens:4d} tokens: {locations}")


def _print_scope(
    name: str, report: CpdReport, minimum_tokens: int, policy: dict
) -> None:
    print(
        f"CPD {name}: {len(report.groups)} blocking duplicate group(s) at >= "
        f"{minimum_tokens} tokens."
    )
    for group in report.groups:
        _print_group(group)
    print(f"CPD {name} duplicate-token coverage:")
    for item in duplicate_coverage(report, policy=policy):
        print(
            f"  {item.scope:15s} {item.percentage:7.3f}% "
            f"({item.duplicated_tokens}/{item.total_tokens} tokens)"
        )


def build_parser() -> argparse.ArgumentParser:
    repo_root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repo-root", type=Path, default=repo_root)
    parser.add_argument("--output-dir", type=Path, default=repo_root / ".build/gate/cpd")
    parser.add_argument("--pmd", default="")
    parser.add_argument(
        "--minimum-tokens",
        type=int,
        help="override the C/C++ duplicate threshold from config/tooling/cpd.json",
    )
    return parser


def _validate_coverage(groups: list[dict]) -> None:
    if not isinstance(groups, list):
        raise CpdError("CPD coverage must be a list")
    names: set[str] = set()
    fallbacks = 0
    for group in groups:
        name = group["name"]
        if not isinstance(name, str) or not name or name in names:
            raise CpdError("CPD coverage names must be nonempty and unique")
        names.add(name)
        for field in ("prefix", "excludePrefix"):
            if field in group and (not isinstance(group[field], str) or not group[field]):
                raise CpdError(f"invalid CPD coverage {field} for {name}")
        fallbacks += "prefix" not in group
    if fallbacks != 1:
        raise CpdError("CPD coverage must have one group without a prefix")


def main() -> int:
    arguments = build_parser().parse_args()
    repo_root = arguments.repo_root.resolve()
    output_dir = arguments.output_dir.resolve()
    try:
        policy_file = repo_root / _POLICY_PATH
        policy = (
            json.loads(policy_file.read_text(encoding="utf-8"))
            if policy_file.is_file()
            else _POLICY
        )
        _validate_coverage(policy["coverage"])
        cpp_minimum = policy["minimumTokens"]["cpp"]
        python_minimum = policy["minimumTokens"]["python"]
        if arguments.minimum_tokens is not None:
            cpp_minimum = arguments.minimum_tokens
        if any(type(value) is not int or not 1 <= value <= 2147483647
               for value in (cpp_minimum, python_minimum)):
            raise CpdError("minimum token threshold must be a positive integer")
        output_dir.mkdir(parents=True, exist_ok=True)
        pmd = resolve_pmd(repo_root, arguments.pmd)
        cpp_extensions = frozenset(policy["extensions"]["cpp"])
        production_sources = collect_sources(
            repo_root, tuple(policy["roots"]["production"]), production=True,
            extensions=cpp_extensions, policy=policy,
        )
        test_sources = collect_sources(
            repo_root, tuple(policy["roots"]["tests_examples"]), production=False,
            extensions=cpp_extensions, policy=policy,
        )
        script_sources = collect_sources(
            repo_root,
            tuple(policy["roots"]["scripts_python"]),
            production=False,
            extensions=frozenset(policy["extensions"]["python"]),
            policy=policy,
        )
        print(
            f"CPD scope: {len(production_sources)} production and "
            f"{len(test_sources)} test/example implementation files, plus "
            f"{len(script_sources)} Python script files."
        )
        production_report = run_scan(
            pmd,
            repo_root,
            output_dir,
            "production",
            "cpp",
            production_sources,
            cpp_minimum,
        )
        test_report = run_scan(
            pmd,
            repo_root,
            output_dir,
            "tests_examples",
            "cpp",
            test_sources,
            cpp_minimum,
        )
        scripts_report = run_scan(
            pmd,
            repo_root,
            output_dir,
            "scripts_python",
            "python",
            script_sources,
            python_minimum,
        )
    except (CpdError, OSError, ValueError, KeyError, TypeError) as error:
        print(f"run_cpd.py: {error}", file=sys.stderr)
        return 2

    _print_scope("production", production_report, cpp_minimum, policy)
    _print_scope("tests/examples", test_report, cpp_minimum, policy)
    _print_scope("scripts/python", scripts_report, python_minimum, policy)
    total_groups = (
        len(production_report.groups)
        + len(test_report.groups)
        + len(scripts_report.groups)
    )
    if total_groups:
        sys.stdout.flush()
        print(
            f"CPD gate failed with {total_groups} duplicate group(s); "
            f"inspect XML reports in {output_dir}",
            file=sys.stderr,
        )
        return 1
    print(
        "CPD gate passed with zero duplicate groups at the configured "
        f"C/C++ and Python thresholds; XML reports: {output_dir}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
