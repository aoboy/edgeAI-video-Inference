# Model pipeline

Target models (both are "COCO SSD-family, VOC-6 classes"):

| Backend | File | Input | Outputs on-device |
|---|---|---|---|
| TFLite-Micro | `models/voc6_ssd_int8.tflite` | int8 300×300 NHWC RGB | raw SSD (layout C) or baked-NMS (layout A) |
| ExecuTorch | `models/voc6_ssd.pte` | uint8 320×320 NHWC RGB | normalized boxes/classes/scores/count (layout A) |

`pg_ssd::decode()` (`app/include/pg/ssd_decode.hpp`) understands all three
layouts:

- **A** — 4 tensors `boxes, classes, scores, num` (NMS inside the graph).
- **B** — 1 tensor class probabilities (micro person-detection style).
- **C** — 2 tensors raw `boxes[1,N,4]`, `scores[1,N,C]` → threshold + firmware
  per-class greedy NMS (IoU 0.45). Boxes may be anchor-encoded (a centered
  placeholder box is reported; the score is real). Proper anchor decode/NMS is
  a phase-2 item. Both unbatched and rank-3 `[1,N,...]` tensors are handled.

The decoder is host-tested by `tests/host/ssd_decode_test.cpp`; run it together
with the C pipeline tests via `make test-host`.

## Why the stock Google SSD needs conversion

The widely distributed
`ssd_mobilenet_v1_quantized_300x300_coco14_sync` tflite contains the
**`TFLite_Detection_PostProcess`** custom op. tflite-micro does not ship it,
and ExecuTorch can't run it either. `env/download_models.sh` therefore fetches
that tarball as the **reference** (weights + labelmap), and the recipe below
re-exports the graph **without** the custom op.

## Recipe A: TFLM int8 model (working path)

The working model A is exported from the SSD-MobileNetV1 TF1 frozen graph
mirrored by Zenodo record **3361502** (the original Google download returns
403). Preprocessing and NMS are pruned, the class heads are narrowed to the
VOC-6 classes, and modern MLIR full-integer quantization produces a real int8
graph. The legacy `from_frozen_graph` plus `inference_type` route is not
sufficient: it left about 27 MB of float weights.

The resulting `models/voc6_ssd_int8.tflite` contract is:

| Property | Value |
|---|---|
| Size / SHA-256 | 6,003,288 B / `1192d21a5e4b48f1d7a03b31b6c9d4edee74c7168b25ddbc9ee81c589835f8a1` |
| Input | uint8 NHWC `[1,300,300,3]`, scale `1/128`, zero point `128` |
| Boxes | float32 `[1917,4]` |
| Scores | float32 `[1,1917,6]`, background column removed |
| Score columns | person, bicycle, car, cat, dog, bottle (`0,1,2,16,17,43`) |
| Person class | score column 0 |
| Decoder | firmware layout C, threshold + per-class NMS; no baked-in NMS |
| Compute | 34 convolutions, approximately 1.099 GMAC |

Reproduce the download and export with the existing task-specific environment:

```bash
make models          # always ensures the frozen graph, even if the .tflite exists
make export-tflite   # INPUT_SIZE=300 (default)
INPUT_SIZE=224 make export-tflite   # ~44% faster, lower accuracy
make blob && make tflite
```

`make models` fetches the frozen graph even when `models/voc6_ssd_int8.tflite`
already exists: the graph is the export *input*, and `make clean` only removes
`build/`, so the model can outlive its source. `make export-tflite` checks for
the graph first and tells you to run `make models` instead of raising a Python
traceback.

The generated blob is never hand-edited. Host int8/float comparisons passed on
Grace Hopper
(`0.7891/0.7776` person), `image2.jpg` (`0.8750/0.8738` person), and
`image1.jpg` (`0.9375` dog, `0.1719/0.1663` person).

Preprocessing is a nearest-neighbour full-frame stretch. An A/B on three real
320x240 frames (same captured pixels, same model) gave person scores: nearest
stretch 0.863/0.680/0.891, bilinear stretch 0.805/0.543/0.562, letterbox
0.750/0.480/0.562 — so the letterbox and bilinear experiments were reverted.
`pg_letterbox_*` and the decoder's content-rect mapping remain in the tree for
other cameras, but the detector uses the plain stretch.

`--input-size` regenerates the SSD anchors and predictor reshape constants,
not just the input tensor: the anchors are a meshgrid expression baked for
300x300. The NumPy port of TF's `MultipleGridAnchorGenerator` reproduces the
graph's own 1917 anchors to 4e-5, which is what makes a different size
trustworthy. At 224 the feature maps are 14/7/4/2/1/1 and the model has 1014 anchors; host
scores on the test images were 0.84 -> 0.76 (Grace Hopper) and 0.82 -> 0.81
(image2) person. In field testing the 224 variant detected a person only
intermittently, so **300 is the default** and 224 is opt-in for latency.

Class pruning is part of the exporter, not a manual step: `prune_classes()`
slices every class head to background plus the six VOC-6 classes and rewrites
their reshape constants. Column pruning left person scores identical to the
full 90-class model (Grace Hopper 0.8438, image2 0.8164 vs 0.8203 — one int8
step) and cut model size from 7.31 MB to 6.00 MB. The firmware maps the six
columns to COCO ids in `pg_ssd::class_for_column()`; a 90-column export would
still decode via the identity mapping.

The graph needs the application resolver additions in `detector_tflite.cpp`
(`QUANTIZE`, `DEQUANTIZE`, `TRANSPOSE`, `UNPACK`, `EXP`, `SLICE`, `PACK`), an
int8 EXP shim, and the int8 LOGISTIC lookup-table kernel. ESP-NN supplies the
convolution/depthwise SIMD kernels; see `env/fetch_esp_nn.sh`.

### Measured on-device latency

GOOUUU at 240 MHz, QIO flash and 80 MHz octal PSRAM, `make tflite-simcam`:
**65 ms preprocess + 5182 ms invoke + 5–15 ms decode** at the default 300x300
input with class pruning, ESP-NN fast requantization and bilinear resize
(5856 + 76 ms before pruning). `INPUT_SIZE=224` measures 37 + 2908 + 3–13 ms
but detects less reliably. The scene's best person score is
0.035/0.031, unchanged by pruning. The LOGISTIC LUT removed about 0.84 s, class pruning about 0.5 s and
`CONFIG_ESP_NN_SKIP_NUDGE` about 0.16 s while preserving scores. This is a functional
real-inference result, not real-time performance; see known-issues K16.

Reproduce the numbers with `make flash-tflite-ov5640-sim && make bench
BENCH_RUNS=3`: the bench parses `tflm time:` per inference and reports
min/avg/max, failing fast when a trace-disabled production image is flashed.

Use `make tflite-simcam` for repeatable real-model diagnostics without camera
input. `make tflite-ov5640` is the connected-sensor production variant and
keeps the 60 s PIR warm-up; `make tflite-ov5640-sim` verifies repeated real
camera frames and inferences (K18 is resolved).

## Recipe B: ExecuTorch .pte

```bash
workon pytorch_cu132              # pinned versions in docs/executorch.md
make execu-host                   # API/contract probe: no weight download
make export-pte                   # experimental full torchvision export
make blob
```

The wrapper converts uint8 NHWC to float NCHW in-graph and emits four layout-A
outputs. It performs fixed top-K selection but **not NMS**; this is documented
as a phase-1 limitation. Validate a full PTE against eager torchvision before
using it.

## Smaller inputs (performance lever)

Both recipes accept an input size override. The current 300×300 int8 graph
takes about 5.9 s to invoke on the S3; a smaller input reduces the spatial
convolution work quadratically at a modest mAP cost, but the large prediction
heads still matter. Change `--input-size` (export) / the converter
`input_shape` and the firmware reads the size from the model — no code change
needed (`detector_tflite.cpp` uses the tensor's dims, not a hard-coded 300).

## Verification checklist before flashing

- [ ] `sha256sum` recorded (download_models.sh and blobify both print it)
- [ ] Model magic bytes: `TFL3` for .tflite
- [ ] TFLM input: uint8 NHWC 1×300×300×3 (scale 1/128, zero point 128), feeding
      the in-graph int8 `QUANTIZE` (or the corresponding contract for a new size)
- [ ] ExecuTorch input: uint8 NHWC 1×320×320×3
- [ ] Output layout matches A, B or C — decode logs a one-time WRN for C
- [ ] Class ids: person must be **0** (COCO indexing; torchvision exports are
      1-based and the export script shifts them)
- [ ] `make execu-host` passes the real-runtime four-output contract probe
