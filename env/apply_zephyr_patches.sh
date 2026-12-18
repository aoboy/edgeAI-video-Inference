#!/usr/bin/env bash
# apply_zephyr_patches.sh — apply the small, reviewed Zephyr fixes required by
# the GOOUUU DVP path. Safe to re-run: an already-applied patch is skipped.
set -euo pipefail

ZEPHYR_BASE="${ZEPHYR_BASE:-${HOME}/zephyrproject/zephyr}"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PATCH_DIR="${SCRIPT_DIR}/patches"

say() { printf '\033[1;32m[patch]\033[0m %s\n' "$*"; }

if [ ! -d "${ZEPHYR_BASE}/.git" ]; then
	say "ERROR: no Zephyr checkout at ${ZEPHYR_BASE}"
	exit 1
fi

for patch in "${PATCH_DIR}"/*.patch; do
	[ -f "${patch}" ] || continue
	name="$(basename "${patch}")"
	if [ "${name}" = "zephyr_esp32_dvp_eof.patch" ] && \
	   grep -q "GOOUUU: latch XCLK" "${ZEPHYR_BASE}/soc/espressif/common/esp_lcd_cam.c" && \
	   grep -q "GOOUUU: a completed frame" "${ZEPHYR_BASE}/drivers/video/video_esp32_dvp.c" && \
	   grep -q 'LOG_DBG("Frame dropped' "${ZEPHYR_BASE}/drivers/video/video_esp32_dvp.c"; then
		say "already applied ${name}"
		continue
	fi
	if git -C "${ZEPHYR_BASE}" apply --check "${patch}" >/dev/null 2>&1; then
		git -C "${ZEPHYR_BASE}" apply "${patch}"
		say "applied ${name}"
	elif git -C "${ZEPHYR_BASE}" apply --reverse --check "${patch}" >/dev/null 2>&1; then
		say "already applied ${name}"
	else
		say "ERROR: ${name} does not apply cleanly; inspect the Zephyr revision"
		exit 1
	fi
done
