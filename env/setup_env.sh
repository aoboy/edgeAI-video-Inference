#!/usr/bin/env bash
# setup_env.sh — bootstrap the person-guard build environment on Xubuntu 26.04 LTS.
#
# Installs (in order):
#   1. apt build dependencies (via sudo, only the standard Zephyr set)
#   2. an existing `west` from the active Python environment, or a project
#      python venv at ~/zephyrproject/.venv with west as a fresh-install fallback
#   3. Zephyr RTOS v4.5.0 workspace at ~/zephyrproject (manifest repo = zephyr)
#      with the tflite-micro module enabled via manifest.project-filter
#   4. the Espressif Xtensa toolchain (west espressif install) used by
#      hal_espressif for ESP32-S3 builds; the Zephyr SDK as a fallback/extra
#      (native_sim only needs the host gcc, so both steps are allowed to warn)
#
# Idempotent: re-running skips completed stages.
set -euo pipefail

WORKSPACE="${HOME}/zephyrproject"
ZEPHYR_REV="v4.5.0"
APT_PKGS=(git cmake ninja-build gperf ccache dfu-util device-tree-compiler wget
          python3 python3-dev python3-pip python3-setuptools python3-wheel
          python3-venv libncurses-dev libsdl2-dev)

say() { printf '\n\033[1;32m[setup]\033[0m %s\n' "$*"; }

# ---- 1. apt deps --------------------------------------------------------------
if command -v cmake >/dev/null 2>&1 && command -v ninja >/dev/null 2>&1 \
   && command -v dtc >/dev/null 2>&1; then
  say "apt deps already present, skipping"
else
  say "installing apt dependencies (sudo required once)"
  sudo apt-get update
  sudo apt-get install -y --no-install-recommends "${APT_PKGS[@]}"
fi

# ---- 2. existing environment, or venv + west for a fresh machine -----------------
mkdir -p "$WORKSPACE"
if command -v west >/dev/null 2>&1; then
  WEST="$(command -v west)"
  say "reusing west from the active environment: $WEST"
elif [ -x "$WORKSPACE/.venv/bin/west" ]; then
  WEST="$WORKSPACE/.venv/bin/west"
  say "reusing west from $WORKSPACE/.venv"
else
  say "creating python venv at $WORKSPACE/.venv and installing west"
  python3 -m venv "$WORKSPACE/.venv"
  "$WORKSPACE/.venv/bin/pip" install --upgrade pip wheel
  "$WORKSPACE/.venv/bin/pip" install west
  WEST="$WORKSPACE/.venv/bin/west"
fi
PYTHON="$(dirname "$WEST")/python"
if [ ! -x "$PYTHON" ]; then
  PYTHON=python3
fi

# ---- 3. Zephyr workspace ---------------------------------------------------------
if [ ! -d "$WORKSPACE/zephyr/.git" ]; then
  say "initializing Zephyr $ZEPHYR_REV workspace at $WORKSPACE"
  "$WEST" init -m https://github.com/zephyrproject-rtos/zephyr --mr "$ZEPHYR_REV" "$WORKSPACE"
  (cd "$WORKSPACE" && "$WEST" config manifest.project-filter -- +tflite-micro)
  (cd "$WORKSPACE" && "$WEST" update)
else
  say "Zephyr workspace already present at $WORKSPACE/zephyr"
  # Make sure tflite-micro is materialized even if the workspace existed
  # before this script learned about it.
  if [ ! -d "$WORKSPACE/modules/lib/tflite-micro" ] && \
     [ ! -d "$WORKSPACE/modules/ai/tflite-micro" ]; then
    say "enabling tflite-micro module and updating"
    (cd "$WORKSPACE" && "$WEST" config manifest.project-filter -- +tflite-micro)
    (cd "$WORKSPACE" && "$WEST" update)
  fi
fi

if "$PYTHON" -c 'import elftools, pykwalify, yaml' >/dev/null 2>&1; then
  say "Zephyr python requirements already present in the active environment"
else
  say "installing missing Zephyr python requirements"
  "$PYTHON" -m pip install -r "$WORKSPACE/zephyr/scripts/requirements.txt"
fi

# ---- 3b. GOOUUU DVP fixes + ESP-NN module ---------------------------------------
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
say "applying reviewed Zephyr DVP patches"
ZEPHYR_BASE="${WORKSPACE}/zephyr" bash "${SCRIPT_DIR}/apply_zephyr_patches.sh"

# The TFLM image needs the ESP32-S3 int8 SIMD kernels. Zephyr's tflite-micro
# module does not depend on esp-nn, so the Makefile passes it as an extra
# Zephyr module (ESP_NN_DIR / ZEPHYR_EXTRA_MODULES). Fetch it at the pinned
# revision; `make tflite` fails early with a pointer to this script if missing.
if [ -f "${SCRIPT_DIR}/fetch_esp_nn.sh" ]; then
  say "fetching ESP-NN module"
  WORKSPACE="${WORKSPACE}" bash "${SCRIPT_DIR}/fetch_esp_nn.sh"
fi

# ---- 4. toolchains ---------------------------------------------------------------
if "$WEST" sdk list 2>/dev/null | grep -q 'xtensa-espressif_esp32s3'; then
  say "ESP32-S3 toolchain already present in the installed Zephyr SDK"
elif [ -d "$WORKSPACE/toolchains" ] || [ -d "$WORKSPACE/modules/hal/espressif/tools" ]; then
  say "Espressif toolchain already present in the workspace"
else
  say "installing Espressif toolchain (west espressif install)"
  (cd "$WORKSPACE" && "$WEST" espressif install) \
    || say "WARNING: west espressif install failed — see docs/known-issues.md #T1"
fi

cat <<EOF

[setup] done. Using:
  west: $WEST

Activate the environment that owns west before building (normally
`workon zephyr_rtos`). If setup created the fallback venv, use:

  export PATH="$WORKSPACE/.venv/bin:\$PATH"

Then:
  make env-check
  make models && make demo     # console pipeline demo, no hardware
  make tflite                  # TFLM firmware image
  make executorch              # ExecuTorch firmware image
EOF
