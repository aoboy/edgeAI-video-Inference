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
    -DEXTRA_DTC_OVERLAY_FILE=/abs/app/overlays/pg_hardware.overlay`

## Common failures

| Symptom | Fix |
|---|---|
| `PG_EMBED_MODEL is on but app/src/generated/ has no blobs` | `make models`, produce `voc6_ssd_int8.tflite` per docs/model-pipeline.md, then `make blob` |
| `west: command not found` | `workon zephyr_rtos`; on a fresh machine run `make setup` |
| Arena alloc fails / AllocateTensors fails | board must enable PSRAM (`CONFIG_ESP_SPIRAM=y`, esp32s3_eye has it) or raise `CONFIG_PG_TFLM_ARENA_BYTES` |
| Unknown Kconfig symbol `VIDEO_ESPRESSIF_DVP`/`VIDEO_OV5640` | symbol renamed in your Zephyr rev — check `zephyr/drivers/video/Kconfig*` and update `app/cfg/tflite.conf` (known-issues #K1) |
| dtc error on `pg,pir` binding | ensure `app/dts/bindings/*.yaml` are present; app-local bindings are picked up automatically |

## Definition of done
`make demo` and `make test-host` pass; the backend you touched builds clean.
