# person-guard — top-level Makefile shim over the Zephyr CMake build.
#
# Every real build is CMake (west build ...). This Makefile only exists so the
# two firmware variants are one keystroke apart:
#
#   make tflite       -> build/tflite      (TensorFlow Lite Micro backend)
#   make executorch   -> build/executorch  (ExecuTorch backend, phase-1 portable+mock)
#   make mock         -> build/mock        (mock detector + synthetic frames)
#   make demo         -> mock image on native_sim, runs the console pipeline now
#
# Configuration lives in app/cfg/*.conf (Kconfig) and app/overlays/*.overlay
# (devicetree). See `make help`.

.DEFAULT_GOAL := help
SHELL := /bin/bash
-include local.mk

PROJECT_ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
APP_DIR      := $(PROJECT_ROOT)/app
CFG_DIR      := $(APP_DIR)/cfg
OV_DIR       := $(APP_DIR)/overlays
BUILD_ROOT   := $(PROJECT_ROOT)/build
MODELS_DIR   := $(PROJECT_ROOT)/models

# Zephyr workspace produced by `make setup` (env/setup_env.sh).
WORKSPACE   ?= $(HOME)/zephyrproject
ZEPHYR_BASE ?= $(WORKSPACE)/zephyr
export ZEPHYR_BASE

# Board: esp32s3_eye is Zephyr's in-tree ESP32-S3 camera-reference board and the
# default carrier for phase 1. Any other ESP32-S3 board works with the mock
# backend; see docs/wiring.md for adapting the DVP overlay to your module.
BOARD ?= esp32s3_eye/esp32s3/procpu

# Hardware overlay (HC-SR501 PIR + buzzer GPIOs). Applied to target builds;
# edit the pin numbers in app/overlays/pg_hardware.overlay to match your header.
HW_OVERLAY := -DEXTRA_DTC_OVERLAY_FILE=$(abspath $(OV_DIR)/pg_hardware.overlay)

# Per-backend Kconfig fragments (EXTRA_CONF_FILE). Camera-hardware settings
# are folded into tflite.conf/executorch.conf because west forwards cmake
# args positionally: passing EXTRA_CONF_FILE twice would silently drop one.
TFLITE_CONF   := -DEXTRA_CONF_FILE=$(abspath $(CFG_DIR)/tflite.conf)
EXECU_CONF    := -DEXTRA_CONF_FILE=$(abspath $(CFG_DIR)/executorch.conf)
MOCK_CONF     := -DEXTRA_CONF_FILE=$(abspath $(CFG_DIR)/mock.conf)
HOST_MOCK_CONF:= -DEXTRA_CONF_FILE=$(abspath $(CFG_DIR)/host_mock.conf)

WEST   ?= west
PYTHON ?= python3
EXECUTORCH_PYTHON ?= $(HOME)/.virtualenvs/pytorch_cu132/bin/python

# Wall-clock limit for `make demo`; Ctrl-C stops it earlier. Fractional seconds
# are accepted by GNU timeout (for example DEMO_TIMEOUT=2.5).
DEMO_TIMEOUT ?= 20

# ---------------------------------------------------------------- targets ----
.PHONY: help setup deps env-check models blob tflite executorch mock demo all \
        flash-tflite flash-execu flash-mock monitor clean pristine \
        test-host export-pte export-pte-smoke execu-host

help:
	@echo "person-guard — ESP32-S3-CAM person detection (Zephyr RTOS)"
	@echo
	@echo "  make env-check      inspect the active Python/Zephyr build environment"
	@echo "  make setup          fresh-machine setup (reuses active west + installed SDK)"
	@echo "  make models         download COCO SSD int8 into models/ (sha256-checked)"
	@echo "  make blob           embed current model blobs as C arrays (tools/blobify.py)"
	@echo
	@echo "  make tflite         build TFLite-Micro firmware   -> build/tflite"
	@echo "  make executorch     build ExecuTorch firmware     -> build/executorch"
	@echo "  make mock           build mock-detector firmware  -> build/mock"
	@echo "  make all            all three firmware images"
	@echo "  make demo           console pipeline on PC for DEMO_TIMEOUT s (default $(DEMO_TIMEOUT))"
	@echo
	@echo "  make flash-tflite   flash build/tflite over USB"
	@echo "  make flash-execu    flash build/executorch over USB"
	@echo "  make monitor        115200 console on the board"
	@echo
	@echo "  make test-host      build+run tests/host (pure core on your PC)"
	@echo "  make export-pte     export the ExecuTorch .pte (host, needs torch)"
	@echo "  make export-pte-smoke  verify ExecuTorch API with a tiny contract graph"
	@echo "  make execu-host     run real ExecuTorch 1.5.1 C++ runtime on the probe"
	@echo "  make clean|pristine wipe build dirs | also remove workspace-local bits"
	@echo
	@echo "Variables: BOARD=$(BOARD)  DEMO_TIMEOUT=$(DEMO_TIMEOUT)"
	@echo "           WORKSPACE=$(WORKSPACE)  ZEPHYR_BASE=$(ZEPHYR_BASE)"

# ---- environment ------------------------------------------------------------
setup: deps
	$(PROJECT_ROOT)/env/setup_env.sh

deps:
	@command -v $(WEST) >/dev/null 2>&1 || { \
	  echo "west not found. Run 'workon zephyr_rtos' (or 'make setup' on a fresh machine)."; exit 1; }

env-check: deps
	@echo "Python:  $$(command -v $(PYTHON)) ($$($(PYTHON) --version 2>&1))"
	@echo "West:    $$(command -v $(WEST)) ($$($(WEST) --version))"
	@echo "Workspace: $$($(WEST) topdir)"
	@echo "Zephyr:  $(ZEPHYR_BASE)"
	@$(WEST) list tflite-micro

models:
	bash $(PROJECT_ROOT)/env/download_models.sh $(MODELS_DIR)

blob:
	$(PYTHON) $(PROJECT_ROOT)/tools/blobify.py --models-dir $(MODELS_DIR) --out-dir $(APP_DIR)/src/generated

# ---- builds (all CMake underneath; west is just the driver) -----------------
# -p auto: pristine when the board/config changes.
define BUILD_CMD
$(WEST) build -p auto -d $(1) -b $(BOARD) $(APP_DIR) -- $(2) $(3)
endef

tflite:
	$(call BUILD_CMD,$(BUILD_ROOT)/tflite,$(TFLITE_CONF) $(HW_OVERLAY))

executorch:
	$(call BUILD_CMD,$(BUILD_ROOT)/executorch,$(EXECU_CONF) $(HW_OVERLAY))

mock:
	$(call BUILD_CMD,$(BUILD_ROOT)/mock,$(MOCK_CONF) $(HW_OVERLAY))

all: tflite executorch mock

# Console demo without hardware: mock detector + synthetic frames + simulated
# PIR pulses, on the host simulator. This is the phase-1 "see detection via
# console" path that needs nothing but `make setup`.
HOST_BOARD ?= native_sim
demo:
	@[[ "$(DEMO_TIMEOUT)" =~ ^[0-9]+([.][0-9]+)?$$ ]] && \
	  awk "BEGIN { exit !($(DEMO_TIMEOUT) > 0) }" || { \
	  echo "DEMO_TIMEOUT must be a positive number of seconds (got '$(DEMO_TIMEOUT)')"; \
	  exit 2; }
	$(WEST) build -p auto -d $(BUILD_ROOT)/demo -b $(HOST_BOARD) $(APP_DIR) -- $(HOST_MOCK_CONF)
	@echo "[demo] running for $(DEMO_TIMEOUT)s — Ctrl-C stops early"
	@start=$$(date +%s); \
	  timeout --foreground "$(DEMO_TIMEOUT)s" \
	    $(BUILD_ROOT)/demo/zephyr/zephyr.exe; \
	  rc=$$?; \
	  elapsed=$$(( $$(date +%s) - start )); \
	  if [ $$rc -eq 124 ] || [ $$rc -eq 130 ] || [ $$rc -eq 143 ]; then \
	    echo "[demo] stopped after $${elapsed}s (limit $(DEMO_TIMEOUT)s)"; \
	  else \
	    exit $$rc; \
	  fi

# ---- flash / monitor ---------------------------------------------------------
flash-tflite:
	$(WEST) flash -d $(BUILD_ROOT)/tflite

flash-execu:
	$(WEST) flash -d $(BUILD_ROOT)/executorch

flash-mock:
	$(WEST) flash -d $(BUILD_ROOT)/mock

# Zephyr's runner monitor for espressif boards; fall back to plain minicom if
# your west version lacks it.
monitor:
	$(WEST) build -d $(BUILD_ROOT)/tflite -t monitor || \
	  minicom -D /dev/ttyUSB0 -b 115200

# ---- host-only helpers -------------------------------------------------------
test-host:
	bash $(PROJECT_ROOT)/tools/run_host_test.sh $(PROJECT_ROOT)

export-pte:
	$(EXECUTORCH_PYTHON) $(PROJECT_ROOT)/tools/export_executorch.py \
	  --out $(MODELS_DIR)/voc6_ssd.pte

export-pte-smoke:
	$(EXECUTORCH_PYTHON) $(PROJECT_ROOT)/tools/export_executorch.py --smoke \
	  --out $(MODELS_DIR)/voc6_ssd_probe.pte

execu-host: export-pte-smoke
	EXECUTORCH_PYTHON=$(EXECUTORCH_PYTHON) \
	  bash $(PROJECT_ROOT)/tools/run_executorch_smoke.sh \
	  $(MODELS_DIR)/voc6_ssd_probe.pte

# ---- housekeeping -------------------------------------------------------------
clean:
	rm -rf $(BUILD_ROOT)

pristine: clean
	rm -rf $(MODELS_DIR)/*.tar.gz
