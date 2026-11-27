# models/

Blobs land here and stay out of git (see ../.gitignore):

| File | Producer | Used by |
|---|---|---|
| `voc6_ssd_reference.tflite` | `make models` (stock Google COCO SSD int8, reference only) | conversion recipe input |
| `voc6_ssd_int8.tflite` | docs/model-pipeline.md recipe | TFLM build (`make blob` → `make tflite`) |
| `voc6_ssd.pte` | `make export-pte` | ExecuTorch build (`make blob`) |
| `*.sha256` | download_models.sh / blobify | reproducibility records |

Never commit weights. `make blob` regenerates `app/src/generated/` from these
files; that directory is generated output too.
