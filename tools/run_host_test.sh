#!/usr/bin/env bash
# run_host_test.sh — build+run the pure-core pipeline test on the workstation.
# No Zephyr, no hardware: compiles the portable files (labels/stats/preprocess/
# detector_mock) with the host compiler and exercises the alarm decision logic.
# Kept dependency-light on purpose (plain cc, no cmake) so it runs anywhere.
set -euo pipefail

ROOT="${1:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)}"
CC="${CC:-gcc}"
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

exec "$OUT/pg_host_test"
