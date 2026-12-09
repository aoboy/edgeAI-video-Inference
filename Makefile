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

# ESP-NN int8 SIMD kernels. Zephyr's tflite-micro module does not depend on
# esp-nn, so the module is passed as ZEPHYR_EXTRA_MODULES from the workspace
# (fetched by `make setup` / env/fetch_esp_nn.sh at a pinned revision).
ESP_NN_DIR ?= $(WORKSPACE)/modules/lib/esp-nn
ESP_NN_MODULE := $(if $(wildcard $(ESP_NN_DIR)/zephyr/module.yml),-DZEPHYR_EXTRA_MODULES=$(ESP_NN_DIR),)

# Board: the GOOUUU carrier's camera pin map is compatible with Zephyr's
# esp32s3_eye reference; the GOOUUU overlay fixes flash geometry and UART0.
# See docs/wiring.md.
BOARD ?= esp32s3_eye/esp32s3/procpu

# Board + wiring overlays for the exact GOOUUU ESP32-S3-CAM (N16R8):
# 16 MB flash, 8 MB PSRAM, UART0 console, AM312 on GPIO47, KY-012 on GPIO21.
BOARD_OVERLAY := $(abspath $(OV_DIR)/goouuu_esp32s3_cam.overlay)
WIRING_OVERLAY := $(abspath $(OV_DIR)/pg_hardware.overlay)
HW_OVERLAY := -DEXTRA_DTC_OVERLAY_FILE="$(BOARD_OVERLAY);$(WIRING_OVERLAY)"
# The connected carrier was identified by its 0x300a/0x300b SCCB ID as an
# OV5640 (0x56/0x40). Keep sensor selection composable for OV2640 carriers.
OV5640_SENSOR_OVERLAY := $(abspath $(OV_DIR)/ov5640_template.overlay)
OV5640_OVERLAY := -DEXTRA_DTC_OVERLAY_FILE="$(BOARD_OVERLAY);$(WIRING_OVERLAY);$(OV5640_SENSOR_OVERLAY)"

FLASH_PORT   ?= /dev/ttyUSB0
MONITOR_PORT ?= /dev/ttyUSB0
MONITOR_BAUD ?= 115200

# Per-backend Kconfig fragments (EXTRA_CONF_FILE). Camera-hardware settings
# are folded into tflite.conf/executorch.conf because west forwards cmake
# args positionally: passing EXTRA_CONF_FILE twice would silently drop one.
TFLITE_CONF   := -DEXTRA_CONF_FILE=$(abspath $(CFG_DIR)/tflite.conf)
# Diagnostic variant: same real TFLM backend, synthetic camera + PIR so the
# embedded model can be exercised independently of the DVP camera path.
TFLITE_SIMCAM_CONF := -DEXTRA_CONF_FILE="$(abspath $(CFG_DIR)/tflite.conf);$(abspath $(CFG_DIR)/tflite_simcam.conf)"
EXECU_CONF    := -DEXTRA_CONF_FILE=$(abspath $(CFG_DIR)/executorch.conf)
MOCK_CONF     := -DEXTRA_CONF_FILE=$(abspath $(CFG_DIR)/mock.conf)
BRINGUP_CONF  := -DEXTRA_CONF_FILE=$(abspath $(CFG_DIR)/bringup.conf)
HOST_MOCK_CONF:= -DEXTRA_CONF_FILE=$(abspath $(CFG_DIR)/host_mock.conf)
TFLITE_OV5640_CONF := -DEXTRA_CONF_FILE="$(abspath $(CFG_DIR)/tflite.conf);$(abspath $(CFG_DIR)/ov5640.conf)"
BRINGUP_OV5640_CONF := -DEXTRA_CONF_FILE="$(abspath $(CFG_DIR)/bringup.conf);$(abspath $(CFG_DIR)/ov5640.conf)"
TFLITE_OV5640_SIM_CONF := -DEXTRA_CONF_FILE="$(abspath $(CFG_DIR)/tflite.conf);$(abspath $(CFG_DIR)/ov5640.conf);$(abspath $(CFG_DIR)/pir_sim.conf)"
SNAPSHOT_CONF := -DEXTRA_CONF_FILE=$(abspath $(CFG_DIR)/snapshot.conf)

WEST   ?= west
PYTHON ?= python3
TFLITE_PYTHON ?= $(HOME)/.virtualenvs/tensorflow/bin/python
EXECUTORCH_PYTHON ?= $(HOME)/.virtualenvs/pytorch_cu132/bin/python

# Wall-clock limit for `make demo`; Ctrl-C stops it earlier. Fractional seconds
# are accepted by GNU timeout (for example DEMO_TIMEOUT=2.5).
DEMO_TIMEOUT ?= 20

# Model input size. 300 is the original SSD-MobileNet size and the accuracy
# baseline; 224 cuts ~44% of the inference time (2908 ms vs 5182 ms) but lost
# detection consistency in the field, so it is opt-in. The firmware reads the
# size from the model, so only the export changes.
INPUT_SIZE ?= 300

# On-device benchmark: number of completed inferences to capture and how long
# to wait for the next console line before giving up.
BENCH_RUNS ?= 3
BENCH_IDLE_TIMEOUT ?= 45

# `make check` runs the no-hardware contract plus every target image. The demo
# is bounded so the gate terminates on its own.
CHECK_DEMO_TIMEOUT ?= 10

# ---------------------------------------------------------------- targets ----
.PHONY: help setup deps env-check models export-tflite blob tflite tflite-simcam \
        tflite-ov5640 tflite-ov5640-sim executorch mock bringup bringup-ov5640 \
        demo all flash-tflite flash-tflite-simcam flash-tflite-ov5640 \
        flash-tflite-ov5640-sim flash-execu flash-mock \
        flash-bringup flash-bringup-ov5640 snapshot fetch-snapshot monitor \
        bench clean pristine test-host check export-pte export-pte-smoke \
        execu-host check-esp-nn

help:
	@echo "person-guard — ESP32-S3-CAM person detection (Zephyr RTOS)"
	@echo
	@echo "  make env-check      inspect the active Python/Zephyr build environment"
	@echo "  make setup          fresh-machine setup (reuses active west + installed SDK)"
	@echo "  make models         download the pinned TF1 SSD graph (sha256-checked)"
	@echo "  make export-tflite  export model A (INPUT_SIZE=$(INPUT_SIZE)) with full-integer quantization"
	@echo "  make blob           embed current model blobs as C arrays (tools/blobify.py)"
	@echo
	@echo "  make tflite         build TFLite-Micro firmware   -> build/tflite"
	@echo "  make tflite-simcam  TFLM + synthetic camera/PIR   -> build/tflite-simcam"
	@echo "  make tflite-ov5640  TFLM + fitted OV5640 camera   -> build/tflite-ov5640"
	@echo "  make tflite-ov5640-sim  real camera/model + simulated PIR trigger"
	@echo "  make executorch     build ExecuTorch firmware     -> build/executorch"
	@echo "  make mock           build mock-detector firmware  -> build/mock"
	@echo "  make bringup        real OV2640 + simulated motion diagnostic image"
	@echo "  make bringup-ov5640 real OV5640 + simulated motion diagnostic image"
	@echo "  make snapshot       OV5640 raw-frame snapshot image (PNG via UART)"
	@echo "  make fetch-snapshot capture one frame and write snapshot.png"
	@echo "  make all            all three firmware images"
	@echo "  make demo           console pipeline on PC for DEMO_TIMEOUT s (default $(DEMO_TIMEOUT))"
	@echo
	@echo "  make flash-tflite   flash build/tflite via $(FLASH_PORT)"
	@echo "  make flash-tflite-simcam  flash the TFLM synthetic-input image"
	@echo "  make flash-tflite-ov5640  flash the TFLM OV5640 image"
	@echo "  make flash-tflite-ov5640-sim  flash the simulated-trigger real-camera image"
	@echo "  make flash-execu    flash build/executorch via $(FLASH_PORT)"
	@echo "  make flash-mock     flash build/mock via $(FLASH_PORT)"
	@echo "  make flash-bringup  flash camera diagnostic via $(FLASH_PORT)"
	@echo "  make flash-bringup-ov5640  flash the OV5640 diagnostic image"
	@echo "  make monitor        $(MONITOR_BAUD) console on $(MONITOR_PORT)"
	@echo
	@echo "  make test-host      build+run tests/host (pure core on your PC)"
	@echo "  make bench          measure on-device inference over $(MONITOR_PORT) (BENCH_RUNS=$(BENCH_RUNS))"
	@echo "  make check          DoD gate: host tests + demo + every target image"
	@echo "  make export-pte     export the ExecuTorch .pte (host, needs torch)"
	@echo "  make export-pte-smoke  verify ExecuTorch API with a tiny contract graph"
	@echo "  make execu-host     run real ExecuTorch 1.5.1 C++ runtime on the probe"
	@echo "  make clean|pristine wipe build dirs | also remove workspace-local bits"
	@echo
	@echo "Variables: BOARD=$(BOARD)  DEMO_TIMEOUT=$(DEMO_TIMEOUT)"
	@echo "           FLASH_PORT=$(FLASH_PORT)  MONITOR_PORT=$(MONITOR_PORT)"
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

# Model A: use the dedicated TensorFlow environment, not the Zephyr one.
FROZEN_GRAPH := $(MODELS_DIR)/ssd_mobilenet_v1_coco_2018_01_28/frozen_inference_graph.pb

export-tflite:
	@test -f $(FROZEN_GRAPH) || { \
	  echo "Missing TF1 frozen graph: $(FROZEN_GRAPH)"; \
	  echo "Run 'make models' first: it always ensures the source graph, even"; \
	  echo "when models/voc6_ssd_int8.tflite already exists."; \
	  exit 1; }
	$(TFLITE_PYTHON) $(PROJECT_ROOT)/tools/export_tflite_int8.py \
	  --frozen-graph $(MODELS_DIR)/ssd_mobilenet_v1_coco_2018_01_28/frozen_inference_graph.pb \
	  --input-size $(INPUT_SIZE) \
	  --output $(MODELS_DIR)/voc6_ssd_int8.tflite

blob:
	$(PYTHON) $(PROJECT_ROOT)/tools/blobify.py --models-dir $(MODELS_DIR) --out-dir $(APP_DIR)/src/generated

# The TFLM image needs ESP-NN: the reference conv kernels need >10 min for
# this graph (1.24 GMAC); the ESP32-S3 SIMD kernels finish an inference in
# ~5.9 s (measured, 240 MHz + 80 MHz octal PSRAM + QIO).
check-esp-nn:
	@test -f $(ESP_NN_DIR)/zephyr/module.yml || { \
	  echo "ESP-NN module not found at $(ESP_NN_DIR)."; \
	  echo "Fetch it with: bash $(PROJECT_ROOT)/env/fetch_esp_nn.sh"; \
	  exit 1; }

# ---- builds (all CMake underneath; west is just the driver) -----------------
# -p auto: pristine when the board/config changes.
define BUILD_CMD
$(WEST) build -p auto -d $(1) -b $(BOARD) $(APP_DIR) -- $(2) $(3)
endef

tflite: check-esp-nn
	$(call BUILD_CMD,$(BUILD_ROOT)/tflite,$(TFLITE_CONF) $(ESP_NN_MODULE) $(HW_OVERLAY))

tflite-simcam: check-esp-nn
	$(call BUILD_CMD,$(BUILD_ROOT)/tflite-simcam,$(TFLITE_SIMCAM_CONF) $(ESP_NN_MODULE) $(HW_OVERLAY))

tflite-ov5640: check-esp-nn
	$(call BUILD_CMD,$(BUILD_ROOT)/tflite-ov5640,$(TFLITE_OV5640_CONF) $(ESP_NN_MODULE) $(OV5640_OVERLAY))

tflite-ov5640-sim: check-esp-nn
	$(call BUILD_CMD,$(BUILD_ROOT)/tflite-ov5640-sim,$(TFLITE_OV5640_SIM_CONF) $(ESP_NN_MODULE) $(OV5640_OVERLAY))

executorch:
	$(call BUILD_CMD,$(BUILD_ROOT)/executorch,$(EXECU_CONF) $(HW_OVERLAY))

mock:
	$(call BUILD_CMD,$(BUILD_ROOT)/mock,$(MOCK_CONF) $(HW_OVERLAY))

bringup:
	$(call BUILD_CMD,$(BUILD_ROOT)/bringup,$(BRINGUP_CONF) $(HW_OVERLAY))

bringup-ov5640:
	$(call BUILD_CMD,$(BUILD_ROOT)/bringup-ov5640,$(BRINGUP_OV5640_CONF) $(OV5640_OVERLAY))

snapshot:
	$(call BUILD_CMD,$(BUILD_ROOT)/snapshot,$(SNAPSHOT_CONF) $(OV5640_OVERLAY))

fetch-snapshot:
	$(PYTHON) $(PROJECT_ROOT)/tools/fetch_snapshot.py --port $(MONITOR_PORT) \
	  --out $(PROJECT_ROOT)/snapshot.png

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
# Each flash target depends on its image: `make clean` removes build/, so a
# flash without a build must build first instead of failing with "not a
# directory". west flash rebuilds incrementally when the tree already exists.
flash-tflite: tflite
	$(WEST) flash -d $(BUILD_ROOT)/tflite --esp-device $(FLASH_PORT)

flash-tflite-simcam: tflite-simcam
	$(WEST) flash -d $(BUILD_ROOT)/tflite-simcam --esp-device $(FLASH_PORT)

flash-tflite-ov5640: tflite-ov5640
	$(WEST) flash -d $(BUILD_ROOT)/tflite-ov5640 --esp-device $(FLASH_PORT)

flash-tflite-ov5640-sim: tflite-ov5640-sim
	$(WEST) flash -d $(BUILD_ROOT)/tflite-ov5640-sim --esp-device $(FLASH_PORT)

flash-execu: executorch
	$(WEST) flash -d $(BUILD_ROOT)/executorch --esp-device $(FLASH_PORT)

flash-mock: mock
	$(WEST) flash -d $(BUILD_ROOT)/mock --esp-device $(FLASH_PORT)

flash-bringup: bringup
	$(WEST) flash -d $(BUILD_ROOT)/bringup --esp-device $(FLASH_PORT)

flash-bringup-ov5640: bringup-ov5640
	$(WEST) flash -d $(BUILD_ROOT)/bringup-ov5640 --esp-device $(FLASH_PORT)

flash-snapshot: snapshot
	$(WEST) flash -d $(BUILD_ROOT)/snapshot --esp-device $(FLASH_PORT)

# The GOOUUU console is UART0 behind the CH340 bridge on /dev/ttyUSB0.
monitor:
	@test -e "$(MONITOR_PORT)" || { \
	  echo "serial device $(MONITOR_PORT) not found (override with MONITOR_PORT=...)"; \
	  exit 1; }
	@echo "Opening $(MONITOR_PORT) at $(MONITOR_BAUD) baud (picocom: Ctrl-A Ctrl-X to quit)"
	@if command -v picocom >/dev/null 2>&1; then \
	  picocom -b $(MONITOR_BAUD) $(MONITOR_PORT); \
	elif command -v minicom >/dev/null 2>&1; then \
	  minicom -D $(MONITOR_PORT) -b $(MONITOR_BAUD); \
	else \
	  echo "install picocom or minicom"; exit 1; \
	fi

# On-device timing: needs a trace-enabled image (tflite-simcam or
# tflite-ov5640-sim) and an idle serial port.
bench:
	$(PYTHON) $(PROJECT_ROOT)/tools/bench_serial.py \
	  --port $(MONITOR_PORT) --runs $(BENCH_RUNS) \
	  --idle-timeout $(BENCH_IDLE_TIMEOUT)

# ---- host-only helpers -------------------------------------------------------
test-host:
	bash $(PROJECT_ROOT)/tools/run_host_test.sh $(PROJECT_ROOT)

# Definition-of-done gate (AGENTS.md): no-hardware contract plus every target
# image. Needs no board; `make bench` is the separate on-device check.
check: test-host
	@echo "[check] host tests: PASS"
	@echo "[check] demo ($(CHECK_DEMO_TIMEOUT)s)"
	@$(MAKE) --no-print-directory demo DEMO_TIMEOUT=$(CHECK_DEMO_TIMEOUT)
	@echo "[check] demo: PASS"
	@$(MAKE) --no-print-directory tflite
	@$(MAKE) --no-print-directory tflite-ov5640
	@$(MAKE) --no-print-directory tflite-simcam
	@$(MAKE) --no-print-directory snapshot
	@$(MAKE) --no-print-directory executorch
	@echo "[check] PASS: host tests, demo, tflite, tflite-ov5640, tflite-simcam, snapshot, executorch"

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
