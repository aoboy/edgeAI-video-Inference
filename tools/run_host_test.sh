#!/usr/bin/env bash
# run_host_test.sh — build+run the portable host test suites on the workstation.
# No Zephyr, no hardware: compiles the pure C core (labels/stats/preprocess/
# detector_mock) and the C++ SSD decoder tests with the host compilers.
# Kept dependency-light on purpose (no cmake) so it runs anywhere.
set -euo pipefail

ROOT="${1:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)}"
CC="${CC:-gcc}"
CXX="${CXX:-g++}"
OUT="$ROOT/build/host-test"

mkdir -p "$OUT"
"$CC" -std=c11 -Wall -Wextra -Werror \
  -I"$ROOT/app/include" \
  "$ROOT/app/src/labels.c" \
  "$ROOT/app/src/stats.c" \
  "$ROOT/app/src/preprocess.c" \
  "$ROOT/app/src/detector_mock.c" \
  "$ROOT/tests/host/host_dispatch.c" \
  "$ROOT/tests/host/main.c" \
  -o "$OUT/pg_host_test"

"$CXX" -std=c++17 -Wall -Wextra -Werror \
  -I"$ROOT/app/include" \
  "$ROOT/tests/host/ssd_decode_test.cpp" \
  -o "$OUT/pg_ssd_decode_test"

"$OUT/pg_host_test"
"$OUT/pg_ssd_decode_test"
