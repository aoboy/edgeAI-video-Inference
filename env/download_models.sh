#!/usr/bin/env bash
# download_models.sh — fetch the frozen TF1 graph used by the model-A export.
#
# The original Google object-detection URL returns 403. Zenodo record 3361502
# carries the same SSD-MobileNetV1 COCO graph and is the pinned source for the
# full-integer export in tools/export_tflite_int8.py.
#
# The frozen graph is an INPUT to `make export-tflite`, so it is fetched even
# when the final models/voc6_ssd_int8.tflite already exists: `make models` after
# a clean checkout must leave a reproducible export possible. Weights and
# generated blobs are git-ignored.
set -euo pipefail

DIR="${1:-models}"
mkdir -p "$DIR"

ARCHIVE="ssd_mobilenet_v1_coco_2018_01_28.tar.gz"
GRAPH_DIR="ssd_mobilenet_v1_coco_2018_01_28"
GRAPH="$DIR/$GRAPH_DIR/frozen_inference_graph.pb"
URL="https://zenodo.org/api/records/3361502/files/$ARCHIVE/content"
SHA256="8788f89108519fd1102b8a5c2ac861cf6d86603571b6ce5bbd1c245b7fe005e3"
TARBALL="$DIR/$ARCHIVE"

if [ -f "$GRAPH" ]; then
  echo "[models] frozen graph already present: $GRAPH"
else
  if [ ! -f "$TARBALL" ]; then
    echo "[models] downloading TF1 frozen graph from Zenodo record 3361502..."
    wget -q --show-progress -O "$TARBALL" "$URL"
  fi
  echo "$SHA256  $TARBALL" | sha256sum -c -
  echo "[models] extracting frozen_inference_graph.pb..."
  tar -xzf "$TARBALL" -C "$DIR" \
    "$GRAPH_DIR/frozen_inference_graph.pb"
fi

if [ -f "$DIR/voc6_ssd_int8.tflite" ]; then
  echo "[models] voc6_ssd_int8.tflite already present; regenerate with make export-tflite."
else
  echo "[models] next: make export-tflite && make blob"
fi

ls -la "$DIR"
