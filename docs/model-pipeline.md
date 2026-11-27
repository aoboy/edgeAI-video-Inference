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
- **C** — 2 tensors raw `boxes[1,N,4]`, `scores[1,N,C]` → threshold + top-k.
  Phase-1 limitation: no NMS and boxes may be anchor-encoded (a centered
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

## Recipe A: TFLM int8 model (recommended path)

1. Get the reference weights (make models).
2. In a TF 2.x environment (`pip install tensorflow==2.15 tensorflow-models-official`),
   rebuild the model with your VOC-6 head and convert **without** the
   post-process op:

```python
import tensorflow as tf

# Base: SSD-MobileNetV1 with a 300x300 input, trained/finetuned so that the
# 6 classes keep COCO ids {0,1,2,16,17,39}. Export WITHOUT
# TFLite_Detection_PostProcess: the converter then emits the raw
# (boxes, scores) tensors -> firmware layout C.
model = ...  # tf.keras SSD graph, see TF object-detection API export steps
converter = tf.lite.TFLiteConverter.from_keras_model(model)
converter.optimizations = [tf.lite.Optimizer.DEFAULT]
converter.representative_dataset = representative_ds  # ~500 VOC-6 images
converter.target_spec.supported_ops = [tf.lite.OpsSet.TFLITE_BUILTINS_INT8]
converter.inference_input_type = tf.int8
converter.inference_output_type = tf.int8
open("voc6_ssd_int8.tflite", "wb").write(converter.convert())
```

3. Put the file at `models/voc6_ssd_int8.tflite`, run `make blob && make tflite`.
4. Sanity check on host first: `make demo` uses the mock backend; then run the
   same frame through `tflite_convert`/Bazel TFLM CI on x86 if you need a
   pre-flash check.

Pragmatic alternative while the recipe is pending: train/convert a **FOMO or
person+objects** model with Edge Impulse — their TFLM exports bake the
post-processing (layout A) and run on tflite-micro unmodified. The class-id
table in `labels.c` then maps their output ids.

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

Both recipes accept an input size override. 300×300 int8 ≈ 400–500 ms on the
S3; 192×192 roughly halves it at a modest mAP cost. Change `--input-size`
(export) / the converter `input_shape` and the firmware reads the size from
the model — no code change needed (`detector_tflite.cpp` uses the tensor's
dims, not a hard-coded 300).

## Verification checklist before flashing

- [ ] `sha256sum` recorded (download_models.sh and blobify both print it)
- [ ] Model magic bytes: `TFL3` for .tflite
- [ ] TFLM input: int8 NHWC 1×300×300×3 (or chosen size)
- [ ] ExecuTorch input: uint8 NHWC 1×320×320×3
- [ ] Output layout matches A, B or C — decode logs a one-time WRN for C
- [ ] Class ids: person must be **0** (COCO indexing; torchvision exports are
      1-based and the export script shifts them)
- [ ] `make execu-host` passes the real-runtime four-output contract probe
