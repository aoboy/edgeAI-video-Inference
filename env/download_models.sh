#!/usr/bin/env bash
# download_models.sh — fetch the frozen TF1 graph used by model A.
#
# The original Google object-detection URL returns 403. Zenodo record 3361502
# carries the same SSD-MobileNetV1 COCO graph and is the pinned source for the
# full-integer export in tools/export_tflite_int8.py. The downloaded graph is
# NOT the firmware model: run `make export-tflite`, then `make blob`.
#
# Weights and generated blobs are intentionally git-ignored.
set -euo pipefail

DIR="${1:-models}"
mkdir -p "$DIR"

ARCHIVE="ssd_mobilenet_v1_coco_2018_01_28.tar.gz"
GRAPH_DIR="$DIR/ssd_mobilenet_v1_coco_2018_01_28"
GRAPH="$GRAPH_DIR/frozen_inference_graph.pb"
URL="https://zenodo.org/api/records/3361502/files/$ARCHIVE/content"
SHA256="8788f89108519fd1102b8a5c2ac861cf6d86603571b6ce5bbd1c245b7fe005e3"
TARBALL="$DIR/$ARCHIVE"

if [ -f "$DIR/voc6_ssd_int8.tflite" ]; then
  echo "[models] voc6_ssd_int8.tflite already present — nothing to do."
elif [ -f "$GRAPH" ]; then
  echo "[models] frozen graph already present — run make export-tflite."
else
  if [ ! -f "$TARBALL" ]; then
    echo "[models] downloading TF1 frozen graph from Zenodo record 3361502..."
    wget -q --show-progress -O "$TARBALL" "$URL"
  fi
  echo "$SHA256  $TARBALL" | sha256sum -c -
  echo "[models] extracting frozen_inference_graph.pb..."
  tar -xzf "$TARBALL" -C "$DIR" \
    "ssd_mobilenet_v1_coco_2018_01_28/frozen_inference_graph.pb"
  echo "[models] next: make export-tflite && make blob"
fi

ls -la "$DIR"
