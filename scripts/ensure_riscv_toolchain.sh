#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
exec "${JH_BOOTSTRAP_CMAKE:-cmake}" -P "${SCRIPT_DIR}/jh_components.cmake" -- component riscv-toolchain "$@"
