#!/usr/bin/env bash
# fetch_esp_nn.sh — fetch the ESP-NN Zephyr module used by the TFLM image.
#
# Zephyr's tflite-micro module has no ESP-NN integration of its own, so this
# repository passes ESP-NN as an extra Zephyr module (see Makefile ESP_NN_DIR /
# ZEPHYR_EXTRA_MODULES). The module supplies the ESP32-S3 int8 SIMD kernels and
# the TFLM kernel replacements; without it the reference conv kernels need more
# than 10 minutes for the 1.24 GMAC SSD graph.
#
# Pinned to sylvioalves/zephyr-esp-nn @ 34e2631. Idempotent: an existing
# checkout at the pinned revision is reused, and local edits are never
# discarded (the script reports the mismatch and exits successfully so a
# developer working on the module can keep building).
set -euo pipefail

WORKSPACE="${WORKSPACE:-${HOME}/zephyrproject}"
ESP_NN_DIR="${ESP_NN_DIR:-${WORKSPACE}/modules/lib/esp-nn}"
ESP_NN_REPO="${ESP_NN_REPO:-https://github.com/sylvioalves/zephyr-esp-nn.git}"
ESP_NN_REV="${ESP_NN_REV:-34e26318303d6d0eea53da43e138df52e4389dc1}"

say() { printf '\n\033[1;32m[esp-nn]\033[0m %s\n' "$*"; }

short_rev() { printf '%s' "${ESP_NN_REV:0:7}"; }

if [ -e "${ESP_NN_DIR}" ] && [ ! -d "${ESP_NN_DIR}/.git" ]; then
	say "ERROR: ${ESP_NN_DIR} exists but is not a git checkout."
	say "Move it aside, then re-run: bash $0"
	exit 1
fi

if [ -d "${ESP_NN_DIR}/.git" ]; then
	current="$(git -C "${ESP_NN_DIR}" rev-parse HEAD 2>/dev/null || true)"

	if [ "${current}" = "${ESP_NN_REV}" ]; then
		say "already at $(short_rev) (${ESP_NN_DIR})"
		exit 0
	fi

	if [ -n "$(git -C "${ESP_NN_DIR}" status --porcelain)" ]; then
		say "local changes in ${ESP_NN_DIR}; leaving them in place"
		say "expected $(short_rev), found ${current:-unknown}"
		exit 0
	fi

	if ! git -C "${ESP_NN_DIR}" cat-file -e "${ESP_NN_REV}^{commit}" 2>/dev/null; then
		say "fetching $(short_rev)"
		git -C "${ESP_NN_DIR}" fetch --quiet origin || true
	fi

	if git -C "${ESP_NN_DIR}" cat-file -e "${ESP_NN_REV}^{commit}" 2>/dev/null; then
		say "checking out $(short_rev)"
		git -C "${ESP_NN_DIR}" checkout --quiet "${ESP_NN_REV}"
		exit 0
	fi

	say "ERROR: $(short_rev) not available from $(git -C "${ESP_NN_DIR}" remote get-url origin)"
	exit 1
fi

say "cloning ${ESP_NN_REPO} -> ${ESP_NN_DIR}"
mkdir -p "$(dirname "${ESP_NN_DIR}")"
git clone --quiet "${ESP_NN_REPO}" "${ESP_NN_DIR}"

if ! git -C "${ESP_NN_DIR}" cat-file -e "${ESP_NN_REV}^{commit}" 2>/dev/null; then
	git -C "${ESP_NN_DIR}" fetch --quiet origin || true
fi

git -C "${ESP_NN_DIR}" checkout --quiet "${ESP_NN_REV}"
say "ready at $(short_rev) (${ESP_NN_DIR})"
