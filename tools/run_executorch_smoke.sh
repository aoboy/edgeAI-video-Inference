#!/usr/bin/env bash
# Build and run the standalone ExecuTorch C++ contract smoke test.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PTE="${1:-$ROOT/models/voc6_ssd_probe.pte}"
PY="${EXECUTORCH_PYTHON:-$HOME/.virtualenvs/pytorch_cu132/bin/python}"
OUT="$ROOT/build/host-test/pg_executorch_smoke"
CXX="${CXX:-g++}"

if [ ! -f "$PTE" ]; then
  echo "missing $PTE; run: make export-pte-smoke" >&2
  exit 2
fi

EXECU_ROOT="$("$PY" -c \
  'import pathlib, executorch; print(pathlib.Path(executorch.__path__[0]))')"
if [ ! -f "$EXECU_ROOT/lib/libexecutorch.so" ]; then
  echo "ExecuTorch runtime libraries not found under $EXECU_ROOT" >&2
  exit 2
fi

mkdir -p "$(dirname "$OUT")"
"$CXX" -std=c++17 -O2 -Wall -Wextra -Werror \
  -Wno-deprecated-declarations \
  -DET_EVENT_TRACER_ENABLED -DET_USE_THREADPOOL \
  -DC10_USING_CUSTOM_GENERATED_MACROS \
  -I"$ROOT/app/include" \
  -I"$EXECU_ROOT/include" \
  -I"$EXECU_ROOT/include/executorch/runtime/core/portable_type/c10" \
  "$ROOT/tools/executorch_smoke.cpp" \
  -Wl,--no-as-needed \
  -L"$EXECU_ROOT/lib" \
  -lexecutorch_kernels_optimized \
  -lexecutorch_backend_xnnpack \
  -lexecutorch_threadpool \
  -lexecutorch \
  -Wl,--enable-new-dtags -Wl,-rpath,"$EXECU_ROOT/lib" \
  -o "$OUT"

exec "$OUT" "$PTE"
