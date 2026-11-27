#!/usr/bin/env bash
# download_models.sh — fetch the reference model(s) into models/.
#
# Fetches the stock Google COCO SSD int8 300x300 tarball as REFERENCE input
# for the conversion recipe (docs/model-pipeline.md). IMPORTANT (see that doc
# and docs/known-issues.md #M2): the stock graph contains the
# TFLite_Detection_PostProcess custom op, which tflite-micro does NOT ship —
# so the stock .tflite cannot run on TFLM as-is. The firmware expects
#   models/voc6_ssd_int8.tflite
# which the recipe produces from this reference model (postprocess removed /
# replaced so pg_ssd::decode() layout C applies).
#
# ExecuTorch users instead produce models/voc6_ssd.pte via
# `make export-pte` (tools/export_executorch.py).
set -euo pipefail

DIR="${1:-models}"
mkdir -p "$DIR"

URL="https://storage.googleapis.com/download.tensorflow.org/models/object_detection/ssd_mobilenet_v1_quantized_300x300_coco14_sync_2018_10_03.tar.gz"
TARBALL="$DIR/ssd_mobilenet_v1_quantized_300x300_coco14_sync_2018_10_03.tar.gz"

if [ -f "$DIR/voc6_ssd_int8.tflite" ]; then
  echo "[models] voc6_ssd_int8.tflite already present — nothing to do."
else
  if [ ! -f "$TARBALL" ]; then
    echo "[models] downloading reference model..."
    wget -q --show-progress -O "$TARBALL" "$URL"
  fi
  echo "[models] sha256 (record it for reproducibility):"
  sha256sum "$TARBALL" | tee "$DIR/reference_model.sha256"

  echo "[models] extracting reference model.tflite + labelmap..."
  tar -xzf "$TARBALL" -C "$DIR"
  if [ -f "$DIR/model.tflite" ]; then
    mv "$DIR/model.tflite" "$DIR/voc6_ssd_reference.tflite"
    echo "[models] reference: $DIR/voc6_ssd_reference.tflite"
  fi
  echo "[models] NOTE: reference graph is NOT TFLM-runnable (Detection_PostProcess op)."
  echo "[models] Follow docs/model-pipeline.md to produce voc6_ssd_int8.tflite."
fi

ls -la "$DIR"
