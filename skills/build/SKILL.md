---
name: pg-build
description: Build person-guard firmware images (TFLM / ExecuTorch / mock) with the Makefile shim and fix the common build failures on Xubuntu.
---

# Build person-guard

## When to use
Any time firmware must be compiled: after source changes, before flashing,
or when CI-ish verification is needed without hardware.

## Steps

1. Activate the existing environment and verify it:
   ```bash
   workon zephyr_rtos
   make env-check
   ```
   `make setup` is only needed for a fresh machine; it reuses an active `west`
   and the installed Zephyr SDK instead of creating a duplicate environment.
2. Build by backend (all CMake underneath; the Makefile only passes config):
   - `make tflite` → `build/tflite` (needs `make models && make blob` first)
   - `make executorch` → `build/executorch`
   - `make mock` → `build/mock` (always builds)
3. Without any hardware, run the console pipeline: `make demo` (native_sim).
4. Machine-readable equivalent:
   `west build -p auto -d build/tflite -b esp32s3_eye/esp32s3/procpu app -- \
    -DEXTRA_CONF_FILE=/abs/app/cfg/tflite.conf \
    -DEXTRA_DTC_OVERLAY_FILE="/abs/app/overlays/goouuu_esp32s3_cam.overlay;/abs/app/overlays/pg_hardware.overlay"`

## Common failures

| Symptom | Fix |
|---|---|
| `PG_EMBED_MODEL is on but app/src/generated/ has no blobs` | `make models`, produce `voc6_ssd_int8.tflite` per docs/model-pipeline.md, then `make blob` |
| `west: command not found` | `workon zephyr_rtos`; on a fresh machine run `make setup` |
| Arena alloc fails / AllocateTensors fails | GOOUUU N16R8 must keep `CONFIG_ESP_SPIRAM=y`; raise `CONFIG_PG_TFLM_ARENA_BYTES` only within the 8 MB PSRAM budget |
| Image too large / wrong flash size | apply `goouuu_esp32s3_cam.overlay` and keep `CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y` (known-issues #K12) |
| dtc error on `pg,pir` binding | ensure `app/dts/bindings/*.yaml` are present; app-local bindings are picked up automatically |

## Definition of done
`make demo` and `make test-host` pass; the backend you touched builds clean.
