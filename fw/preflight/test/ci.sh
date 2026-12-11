#!/usr/bin/env bash
# Builds the preflight image and runs its checks (#166). ESP-IDF's environment must be
# loaded already, and qemu-system-xtensa on PATH.
set -euo pipefail

cd "$(dirname "${BASH_SOURCE[0]}")/.."

idf.py build
python3 test/guard_test.py
python3 test/check_no_efuse.py build
python3 test/qemu_test.py build
