---
name: pg-models
description: Obtain, convert, embed and verify the VOC-6 detection models for both backends (TFLM .tflite and ExecuTorch .pte).
---

# Models: fetch → convert → embed

## When to use
First setup, after changing class set, or after a model re-export.

## TFLM path (primary)

1. `make models` — downloads the stock COCO SSD int8 300x300 reference and
   records its sha256.
2. `workon tensorflow`, then follow `docs/model-pipeline.md` to produce `models/voc6_ssd_int8.tflite`
   (the stock graph carries TFLite_Detection_PostProcess, which tflite-micro
   cannot execute; the recipe strips/replaces it → raw outputs, layout C).
3. `make blob` — embeds it as `app/src/generated/model_tflite.c`
   (16-byte aligned `pg_model_blob[]`, sha256 in the header comment).
4. Verify: `make tflite` links, boot log prints
   `[PG][DET] TFLM ready: arena used ... B`.

## ExecuTorch path

1. `workon pytorch_cu132` — provides the pinned torch/torchvision/ExecuTorch
   versions recorded in docs/executorch.md. Do not reinstall them.
2. `make export-pte` → `models/voc6_ssd.pte` (post-processing baked into the
   graph → layout A).
3. `make blob` embeds it as `model_pte.c`.
4. Real execution happens on native_sim (host). On ESP32-S3 the backend is a
   documented stub until an Xtensa backend lands.

## Verify any model before trusting it

```bash
sha256sum models/*.tflite models/*.pte
python3 - <<'EOF'
import struct, sys
# quick sanity: flatbuffer magic "TFL3" / executorch "PTRC"-family container
p = sys.argv[1]; head = open(p,'rb').read(8)
print(p, head[:4])
EOF
```

## Class contract
VOC-6 = person(0), bicycle(1), car(2), cat(16), dog(17), bottle(39) — COCO
ids, mapped in `app/src/labels.c`. Only `person ≥ CONFIG_PG_DET_THRESHOLD_PCT`
(default 60 %) triggers the 4 s buzzer.
