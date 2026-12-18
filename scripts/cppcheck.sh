#!/usr/bin/env bash
# Runs the cppcheck build pinned by the jhbase component (cppcheck_version.conf
# in third_party/jhbase/third_party) with the
# given arguments; fails with the repair command when it is missing or stale.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CPPCHECK="$("${JH_BOOTSTRAP_CMAKE:-cmake}" -P "${SCRIPT_DIR}/jh_components.cmake" -- tool-path cppcheck)"
exec "${CPPCHECK}" "$@"
