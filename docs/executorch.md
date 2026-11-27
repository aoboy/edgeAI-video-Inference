# ExecuTorch: current state and plan

## Status (phase 1) — portable + mock

PyTorch ExecuTorch ships backends for XNNPACK (ARM/x86), CoreML, MPS, Vulkan,
Qualcomm, MediaTek, Cadence, Arm Ethos-U. **There is no mainline Xtensa/ESP32
backend today.** That is the single most important fact for this phase.

What the repo therefore delivers, per the agreed scope:

| Build | What runs | Where |
|---|---|---|
| `make executorch` on **native_sim** | real ExecuTorch portable runtime + XNNPACK kernels executing `voc6_ssd.pte` | your Xubuntu workstation |
| `make executorch` on **esp32s3_eye** | portable stub: same vtable, mock schedule, explicit `[PG][EXECU] stub` notices | target |
| `make tflite` on **esp32s3_eye** | real on-target inference (TFLM) | target |

The stub exists so the whole pipeline (IR → CAM → DET → BUZ 4 s → cooldown)
is exercised on hardware *today*, and swapping in a real backend later is a
single-file change (`detector_execu.cpp`), not a refactor.

## Running the real host path

```bash
pip install torch torchvision executorch   # see versions below
make export-pte                            # tools/export_executorch.py
make blob                                  # embeds voc6_ssd.pte
west build -p auto -d build/execu-host -b native_sim app -- \
  -DEXTRA_CONF_FILE=$PWD/app/cfg/host_executorch.conf
./build/execu-host/zephyr/zephyr.exe
```

API-churn warning (in code comments too): `BufferDataLoader` and `from_blob`
signatures have changed across releases; when you pin an ExecuTorch version,
adapt those two call sites in `detector_execu.cpp` first.

## Versions

Pin (and record here) the versions you validated, e.g.:

```
torch            2.x.y
executorch       2026-xx snapshot you validated   # fill in on first run
torchvision      matching torch
```

## Phase 3 target-side plan (research, not promises)

1. **Watch upstream**: PyTorch ExecuTorch RFCs/backends for Xtensa; Espressif's
   esp-ml/esp-dl as the likely carrier of an ESP-S3 backend.
2. **Interim real inference on target stays TFLM** (phase 1 already works).
3. If/when an Xtensa backend lands: implement `pg_backend_execu_api()` against
   it, keep the vtable, re-run `skills/bench`, compare against TFLM numbers.
4. Alternative worth tracking: ExecuTorch **Vulkan/Metal-class** backends won't
   help here; the realistic target backends are Xtensa-NN (Espressif) or a
   portable-kernels-only float path (slow: expect 10× TFLM latency).

## Honest limitations

- `.pte` sizes are larger than int8 `.tflite` (float weights unless you
  quantize in the export graph); flash is fine (16 MB boards), cache/XIP perf
  is the watch item.
- No CI in phase 1 executes the real host path automatically — run it manually
  once after `make export-pte`.
