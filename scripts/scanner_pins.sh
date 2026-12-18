# Sourced by scripts/install_host_tools.sh, scripts/check_vulnerabilities.sh
# and the complexity stage of runalltests.sh: the scanner builds pinned in
# third_party/osv_scanner_version.conf and third_party/cve_bin_tool_version.conf,
# and the code metrics tool pinned in third_party/metrixpp_version.conf.

PINS_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# shellcheck source=../third_party/osv_scanner_version.conf
source "${PINS_ROOT}/third_party/osv_scanner_version.conf"
# shellcheck source=../third_party/cve_bin_tool_version.conf
source "${PINS_ROOT}/third_party/cve_bin_tool_version.conf"
# shellcheck source=../third_party/metrixpp_version.conf
source "${PINS_ROOT}/third_party/metrixpp_version.conf"

# Where scripts/install_host_tools.sh installs each tool: osv-scanner into
# /usr/local/bin (JH_OSV_SCANNER_DIR overrides it), cve-bin-tool and metrix++
# through pipx into ~/.local/bin. The tool check, the scan and the complexity
# stage run exactly these files, so another copy earlier in PATH changes
# nothing.
scanner_bin() {
    case "$1" in
        osv-scanner) printf '%s\n' "${JH_OSV_SCANNER_DIR:-/usr/local/bin}/osv-scanner" ;;
        cve-bin-tool | metrix++) printf '%s\n' "${HOME}/.local/bin/$1" ;;
    esac
}

# Prints the installed scanner $1; fails when it is not installed.
scanner_path() {
    local path
    path="$(scanner_bin "$1")"
    [[ -x "${path}" ]] && printf '%s\n' "${path}"
}

# The Python of the pipx environment that runs the tool at path $1.
pipx_python() {
    printf '%s\n' "$(dirname "$(readlink -f "$1")")/python"
}

# Prints the version scanner $1 at path $2 reports, or nothing; never fails,
# so callers under set -e report the mismatch themselves. Metrix++ has no
# version option: its pipx environment names the installed distribution.
scanner_version() {
    case "$1" in
        osv-scanner)
            { "$2" --version 2>/dev/null || true; } | sed -n 's/^osv-scanner version: //p'
            ;;
        cve-bin-tool)
            { "$2" --version 2>/dev/null || true; } | sed -n 's/^\([0-9][0-9.]*\)$/\1/p' | tail -n 1
            ;;
        metrix++)
            { "$(pipx_python "$2")" -I -c \
                'from importlib.metadata import version; print(version("metrixpp"))' 2>/dev/null ||
                true; } | sed -n 's/^\([0-9][0-9.]*\)$/\1/p'
            ;;
    esac
}

scanner_pin() {
    case "$1" in
        osv-scanner) printf '%s\n' "${OSV_SCANNER_VERSION}" ;;
        cve-bin-tool) printf '%s@%s\n' "${CVE_BIN_TOOL_VERSION}" "${CVE_BIN_TOOL_COMMIT}" ;;
        metrix++) printf '%s@%s\n' "${METRIXPP_VERSION}" "${METRIXPP_COMMIT}" ;;
    esac
}

# Verify pip's source-archive record of distribution $2 using the Python
# environment of the tool at path $1: it must name SHA-256 $3.
pipx_source_is_pinned() {
    local python
    python="$(pipx_python "$1")"
    [[ -x "${python}" ]] || return 1
    "${python}" -I - "$2" "$3" <<'PY'
import json
import sys
from importlib.metadata import PackageNotFoundError, distribution

try:
    record = json.loads(distribution(sys.argv[1]).read_text("direct_url.json"))
    archive = record["archive_info"]
    digest = archive.get("hashes", {}).get("sha256")
    if digest is None:
        digest = archive.get("hash", "").removeprefix("sha256=")
except (PackageNotFoundError, OSError, ValueError, TypeError, KeyError, AttributeError):
    sys.exit(1)
sys.exit(0 if digest == sys.argv[2] else 1)
PY
}

# Fails, printing "<scanner> <version> at <path>, pinned <version>", when
# scanner $1 at path $2 is not its pinned build.
scanner_is_pinned() {
    local version pin
    version="$(scanner_version "$1" "$2")"
    pin="$(scanner_pin "$1")"
    case "$1" in
        cve-bin-tool)
            if [[ "${version}" == "${CVE_BIN_TOOL_VERSION}" ]] &&
                pipx_source_is_pinned "$2" cve-bin-tool "${CVE_BIN_TOOL_SHA256}"; then
                return 0
            fi
            ;;
        metrix++)
            if [[ "${version}" == "${METRIXPP_VERSION}" ]] &&
                pipx_source_is_pinned "$2" metrixpp "${METRIXPP_SHA256}"; then
                return 0
            fi
            ;;
        *)
            if [[ "${version}" == "${pin}" ]]; then
                return 0
            fi
            ;;
    esac
    printf '%s %s at %s, pinned %s\n' "$1" "${version:-unknown}" "$2" "${pin}"
    return 1
}
