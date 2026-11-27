#!/usr/bin/env python3
"""export_executorch.py — export the VOC-6 detector to an ExecuTorch .pte.

HOST-ONLY tool (run on your Xubuntu workstation, never on the target).
Requires:  pip install torch torchvision executorch
Versions are pinned in docs/executorch.md; ExecuTorch's Python API moves fast.

What it does:
  1. Loads a PyTorch SSD detector (default: torchvision ssdlite320_mobilenet_v3
     trained on COCO — covers the VOC-6 class ids directly).
  2. Wraps it into a forward(image:int8[1,300,300,3]) -> (boxes, scores, labels)
     module with post-processing baked in (score threshold + NMS), so the
     on-target decode needs no NMS (matching pg_ssd::decode layout A).
  3. torch.export -> to_edge() -> lower with the XNNPACK partitioner ->
     to_executorch() -> save voc6_ssd.pte.

Phase-1 honesty note: this script is the documented entry point and is kept
runnable; NMS-in-graph export is the one step that historically needs a
couple of manual tweaks per ExecuTorch release. If export fails, read the
error and docs/executorch.md — the TFLM path (voc6_ssd_int8.tflite) is the
primary phase-1 model and does not depend on this script.
"""
import argparse
import sys


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--out", default="models/voc6_ssd.pte")
    ap.add_argument("--input-size", type=int, default=300)
    args = ap.parse_args()

    try:
        import torch
        import torchvision
    except ImportError as e:
        print(f"missing deps: {e}\n"
              "pip install torch torchvision executorch  (see docs/executorch.md)")
        return 1

    try:
        from executorch.exir import to_edge
        from executorch.backends.xnnpack.partitioners.xnnpack_partitioner import (
            XnnpackPartitioner,
        )
    except ImportError as e:
        print(f"executorch not installed: {e}")
        return 1

    import torch.nn as nn

    class PersonGuardDetector(nn.Module):
        """SSD with VOC-6-friendly outputs and post-processing baked in."""

        def __init__(self, input_size: int):
            super().__init__()
            self.base = torchvision.models.detection.ssdlite320_mobilenet_v3_large(
                weights="DEFAULT")
            self.base.eval()
            self.input_size = input_size

        def forward(self, image: torch.Tensor):
            # torchvision's SSD returns a list of dicts in eval mode.
            with torch.no_grad():
                dets = self.base(image)[0]
            boxes = dets["boxes"]      # [N,4] xyxy, normalized [0..W,0..H]
            scores = dets["scores"]    # [N]
            labels = dets["labels"]    # [N] COCO ids (person == 1 in torchvision!)
            # torchvision uses 1-based labels; shift to 0-based COCO ids so the
            # firmware's pg_label_for() mapping (person==0) matches.
            return boxes, scores, labels - 1

    model = PersonGuardDetector(args.input_size)
    example = torch.randint(0, 256, (1, args.input_size, args.input_size, 3),
                            dtype=torch.uint8).float().div(255.0)

    print("exporting: torch.export ...")
    ep = torch.export.export(model, (example,))
    print("exporting: to_edge ...")
    edge = to_edge(ep)
    print("lowering: XNNPACK partitioner ...")
    lowered = edge.to_executorch(config=None) if False else edge.transform_for_execution(
        [XnnpackPartitioner()]).to_executorch()
    with open(args.out, "wb") as f:
        f.write(lowered.buffer)
    print(f"wrote {args.out} ({len(lowered.buffer)} B). Embed it: make blob")
    return 0


if __name__ == "__main__":
    sys.exit(main())
