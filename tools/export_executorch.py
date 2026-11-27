#!/usr/bin/env python3
"""Export the VOC-6 detector to an ExecuTorch .pte.

HOST-ONLY tool. Activate the validated environment first:

    workon pytorch_cu132

Installed/validated versions are recorded in docs/executorch.md.

Graph contract (must match app/src/detector_execu.cpp):
  input:  uint8 NHWC [1, 320, 320, 3], RGB in [0, 255]
  output: boxes   float32 [K, 4], normalized y0,x0,y1,x1
          classes int32   [K], zero-based COCO ids (person == 0)
          scores  float32 [K]
          count   int32   [1], equal to K

The wrapper converts NHWC uint8 to torchvision's float NCHW input in-graph.
It returns a fixed top-K by foreground score and deliberately does not perform
NMS: this is the same phase-1 limitation as raw TFLite SSD layout C. Duplicate
boxes are possible; the firmware still applies its confidence threshold.

``--smoke`` exports a tiny contract-only graph and does not download weights.
It validates the Python/ExecuTorch API path and tensor order, not detector
accuracy. A full export remains experimental until compared against eager
torchvision output on a real image.
"""
import argparse
import sys


class PersonGuardDetector:
    """Constructed lazily so --smoke never imports/downloads model weights."""

    @staticmethod
    def build(input_size: int, topk: int):
        import torch
        import torch.nn as nn
        import torchvision
        from torchvision.ops import boxes as box_ops
        import torch.nn.functional as F

        class Wrapper(nn.Module):
            def __init__(self):
                super().__init__()
                self.base = (
                    torchvision.models.detection.ssdlite320_mobilenet_v3_large(
                        weights="DEFAULT"
                    )
                )
                self.base.eval()
                self.input_size = input_size
                self.topk = topk

            def forward(self, image: torch.Tensor):
                # image: uint8 NHWC -> float NCHW in [0,1].
                x = image.to(torch.float32).div(255.0).permute(0, 3, 1, 2)
                images, _ = self.base.transform([x[0]], None)
                features = self.base.backbone(images.tensors)

                if isinstance(features, torch.Tensor):
                    features = {"0": features}
                features = list(features.values())

                head_outputs = self.base.head(features)
                anchors = self.base.anchor_generator(images, features)[0]
                boxes = self.base.box_coder.decode_single(
                    head_outputs["bbox_regression"][0], anchors
                )
                height, width = images.image_sizes[0]
                boxes = box_ops.clip_boxes_to_image(boxes, (height, width))

                scores = F.softmax(head_outputs["cls_logits"][0], dim=-1)
                foreground = scores[:, 1:]  # drop background
                classes_per_anchor = foreground.shape[1]
                flat = foreground.reshape(-1)
                count = min(self.topk, flat.numel())
                top_scores, top_idx = torch.topk(flat, count)

                anchor_idx = torch.div(
                    top_idx, classes_per_anchor, rounding_mode="floor"
                )
                class_idx = torch.remainder(top_idx, classes_per_anchor) + 1
                selected_boxes = boxes[anchor_idx]

                # torvision emits pixel-space x0,y0,x1,y1; layout A wants
                # normalized y0,x0,y1,x1 with zero-based class ids.
                scale = torch.tensor(
                    [width, height, width, height],
                    dtype=selected_boxes.dtype,
                    device=selected_boxes.device,
                )
                normalized = selected_boxes / scale
                boxes_yxyx = normalized[:, [1, 0, 3, 2]]

                return (
                    boxes_yxyx,
                    (class_idx - 1).to(torch.int32),
                    top_scores,
                    torch.full(
                        (1,),
                        count,
                        dtype=torch.int32,
                        device=top_scores.device,
                    ),
                )

        return Wrapper()


class ContractProbe:
    """Tiny export-only graph with the real input/output contract."""

    @staticmethod
    def build(input_size: int, topk: int):
        import torch
        import torch.nn as nn

        class Probe(nn.Module):
            def __init__(self):
                super().__init__()
                self.input_size = input_size
                self.topk = topk

            def forward(self, image: torch.Tensor):
                boxes = torch.tensor(
                    [
                        [0.10, 0.10, 0.40, 0.40],
                        [0.20, 0.20, 0.50, 0.50],
                        [0.30, 0.30, 0.60, 0.60],
                        [0.40, 0.40, 0.70, 0.70],
                    ],
                    dtype=torch.float32,
                    device=image.device,
                )
                classes = torch.tensor(
                    [0, 39, 2, 0], dtype=torch.int32, device=image.device
                )
                scores = torch.tensor(
                    [0.93, 0.81, 0.72, 0.61],
                    dtype=torch.float32,
                    device=image.device,
                )
                count = torch.tensor(
                    [4], dtype=torch.int32, device=image.device
                )
                return boxes, classes, scores, count

        return Probe()


def export(model, input_size: int, out_path: str) -> int:
    import torch
    from executorch.backends.xnnpack.partition.xnnpack_partitioner import (
        XnnpackPartitioner,
    )
    from executorch.exir import to_edge_transform_and_lower

    example = torch.zeros(
        (1, input_size, input_size, 3), dtype=torch.uint8
    )
    print("exporting: torch.export ...")
    program = torch.export.export(model, (example,), strict=False)
    print("lowering: XNNPACK partitioner ...")
    edge = to_edge_transform_and_lower(program, partitioner=[XnnpackPartitioner()])
    executable = edge.to_executorch()
    with open(out_path, "wb") as handle:
        handle.write(executable.buffer)
    print(f"wrote {out_path} ({len(executable.buffer)} B)")
    print("embed with: make blob")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", default="models/voc6_ssd.pte")
    parser.add_argument("--input-size", type=int, default=320)
    parser.add_argument("--topk", type=int, default=100)
    parser.add_argument(
        "--smoke",
        action="store_true",
        help="export a tiny contract probe instead of torchvision weights",
    )
    args = parser.parse_args()

    if args.input_size <= 0 or args.topk <= 0:
        parser.error("--input-size and --topk must be positive")

    try:
        import torch  # noqa: F401
        from executorch.exir import to_edge_transform_and_lower  # noqa: F401
    except ImportError as exc:
        print(
            f"missing deps: {exc}\n"
            "Run 'workon pytorch_cu132' (see docs/executorch.md)."
        )
        return 1

    if args.smoke:
        model = ContractProbe.build(args.input_size, args.topk)
    else:
        model = PersonGuardDetector.build(args.input_size, args.topk)

    try:
        return export(model, args.input_size, args.out)
    except Exception as exc:  # ExecuTorch export failures are API-specific.
        print(f"export failed: {type(exc).__name__}: {exc}", file=sys.stderr)
        print(
            "Try --smoke to verify the installed API/contract. Full torchvision "
            "NMS-free export is experimental; see docs/executorch.md.",
            file=sys.stderr,
        )
        return 2


if __name__ == "__main__":
    sys.exit(main())
