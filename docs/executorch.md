# ExecuTorch: current state and plan

## Status (phase 1)

PyTorch ExecuTorch still has **no mainline Xtensa/ESP32-S3 backend**. The
ESP32-S3 firmware therefore runs the documented portable stub, while the host
provides two validated paths:

| Path | What runs | Command |
|---|---|---|
| ESP32-S3 `make executorch` | portable stub + mock detections, same vtable and console contract | `make executorch` |
| Host API/contract probe | real ExecuTorch 1.5.1 C++ runtime loads and executes a `.pte`, then the firmware SSD decoder consumes its outputs | `make execu-host` |
| Full model export | torchvision SSDLite graph, experimental | `make export-pte` |

The installed wheel ships **shared x86-64 libraries**. Zephyr's `native_sim`
produces a static/relocatable image, so the real wheel cannot be linked into
that simulator. The verified host path is therefore
`tools/executorch_smoke.cpp`, a standalone C++ harness, not a native_sim
firmware image.

## Validated versions (2026-11-27)

```text
Python       3.14.4
torch        2.14.1+cu132
torchvision  0.29.1+cu132
executorch   1.5.1
```

Activate with `workon pytorch_cu132`. Do not install into `zephyr_rtos`.

## Tensor contract

The exporter and runtime use:

| Direction | Tensor | Shape / dtype |
|---|---|---|
| Input | NHWC RGB, raw 0–255 | `uint8[1,320,320,3]` |
| Output 0 | boxes, normalized y0,x0,y1,x1 | `float32[K,4]` |
| Output 1 | classes, zero-based COCO ids (person = 0) | `int32[K]` |
| Output 2 | scores | `float32[K]` |
| Output 3 | count | `int32[1]`; equals `K` |

The graph performs NHWC→NCHW, `uint8`→`float32`, and division by 255. The
firmware applies its confidence threshold after execution.

## Commands

```bash
# API + four-output contract smoke (no weight download)
make execu-host

# Experimental real torchvision export
workon pytorch_cu132
make export-pte
make blob
```

`make execu-host` writes `models/voc6_ssd_probe.pte`, compiles the standalone
harness against the installed runtime, executes it, and asserts four outputs
and four decoded detections. This verifies the Python exporter API, C++ runtime,
tensor order, dtypes, and shared decoder agreement.

## Honest limitations

- The full detector wrapper returns a fixed top-K by foreground score and does
  **not** perform NMS. Duplicate boxes are possible; this matches the phase-1
  raw-SSD limitation, not a production detector.
- Full torchvision export is experimental. A successful `.pte` must still be
  compared against eager torchvision outputs on real images.
- No target-side ExecuTorch execution is claimed. TFLM remains the production
  ESP32-S3 inference path.
- ExecuTorch does not run inside `native_sim`; the wheel's shared-library model
  is incompatible with Zephyr's static simulator build.

## Phase 3 target-side plan

1. Track upstream Xtensa/ESP32-S3 ExecuTorch backends.
2. Keep TFLM as production until an Xtensa backend matches its latency.
3. If one lands, implement `pg_backend_execu_api()` against it, preserve the
   vtable, and compare against TFLM using `skills/bench`.
4. Add a real-image parity test between eager torchvision, the `.pte` host
   harness, and the firmware decoder.
