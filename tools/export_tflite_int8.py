#!/usr/bin/env python3
"""Export the TFLM SSD-MobileNetV1 graph with full-integer quantization.

The TF1 frozen graph is pruned before preprocessing/NMS, and the class heads
are narrowed to the VOC-6 classes the firmware reports. The exported model
keeps decoded boxes and background-free class scores, which the firmware's
layout-C SSD decoder consumes directly. Run with the `tensorflow` virtualenv;
see docs/model-pipeline.md for the resulting tensor contract.
"""

import argparse
import hashlib
from pathlib import Path

import numpy as np
import tensorflow as tf

INPUT_NAME = "normalized_input_image_tensor"
OUTPUT_NAMES = ("Postprocessor/Decode/transpose_1", "Postprocessor/Slice")
BASE_SIZE = 300

# SSD anchor parameters from the graph's pipeline.config.
MIN_SCALE = np.float32(0.2)
MAX_SCALE = np.float32(0.95)
ASPECT_RATIOS = [np.float32(v) for v in (1.0, 2.0, 0.5, 3.0, 1.0 / 3.0)]
NUM_LAYERS = 6


def _layer_specs():
    """Port of MultipleGridAnchorGenerator.create_ssd_anchors()."""
    scales = [MIN_SCALE + (MAX_SCALE - MIN_SCALE) * np.float32(i) /
              np.float32(NUM_LAYERS - 1) for i in range(NUM_LAYERS)] + \
             [np.float32(1.0)]
    specs = []
    for layer in range(NUM_LAYERS):
        scale, scale_next = scales[layer], scales[layer + 1]
        if layer == 0:  # reduce_boxes_in_lowest_layer
            specs.append(([np.float32(0.1), scale, scale],
                          [np.float32(1.0), np.float32(2.0), np.float32(0.5)]))
        else:
            specs.append(([scale] * len(ASPECT_RATIOS) +
                          [np.sqrt(scale * scale_next)],
                          list(ASPECT_RATIOS) + [np.float32(1.0)]))
    return specs


def _grids_for_input(size):
    """Feature-map sizes for ssd_mobilenet_v1 at a square input."""
    h16 = (size + 15) // 16
    h32 = (size + 31) // 32
    grids = [(h16, h16), (h32, h32)]
    h = h32
    for _ in range(4):
        h = (h + 1) // 2
        grids.append((h, h))
    return grids


def _anchors_for_grids(grids):
    """Normalized SSD anchors; validated against the 300x300 graph constant."""
    out = []
    for (gh, gw), (scales, ratios) in zip(grids, _layer_specs()):
        scales = np.asarray(scales, dtype=np.float32)
        ratios = np.asarray(ratios, dtype=np.float32)
        heights = scales / np.sqrt(ratios)
        widths = scales * np.sqrt(ratios)
        stride_y, stride_x = np.float32(1.0) / gh, np.float32(1.0) / gw
        off_y = np.float32(0.5) * stride_y
        off_x = np.float32(0.5) * stride_x
        cy = np.arange(gh, dtype=np.float32) * stride_y + off_y
        cx = np.arange(gw, dtype=np.float32) * stride_x + off_x

        # TF order: height, then width, then box spec fastest.
        cy_g = np.repeat(cy, gw * len(scales))
        cx_g = np.tile(np.repeat(cx, len(scales)), gh)
        h_g = np.tile(heights, gh * gw)
        w_g = np.tile(widths, gh * gw)
        out.append(np.stack([cy_g - np.float32(0.5) * h_g,
                             cx_g - np.float32(0.5) * w_g,
                             cy_g + np.float32(0.5) * h_g,
                             cx_g + np.float32(0.5) * w_g], axis=1))
    return np.concatenate(out, axis=0)

# COCO labelmap ids kept in the class heads, in output-column order. The graph
# keeps 91 raw columns per anchor (background + 90 classes); 0 is retained so
# the existing background Slice still yields these six columns in order.
KEEP_CLASS_IDS = (0, 1, 2, 3, 17, 18, 44)  # bg, person, bicycle, car, cat, dog, bottle
RAW_CLASSES = 91


def _tensor_value(node: tf.compat.v1.NodeDef) -> np.ndarray:
    return tf.make_ndarray(node.attr["value"].tensor)


def _set_tensor(node: tf.compat.v1.NodeDef, array: np.ndarray) -> None:
    node.attr["value"].tensor.CopyFrom(tf.make_tensor_proto(array))


def prune_classes(graph_def: tf.compat.v1.GraphDef) -> None:
    """Slice class-head weights/biases and their reshape constants to VOC-6.

    The class heads dominate inference time on the ESP32-S3 (the 6-anchor
    1024-channel head is ~4.5x more compute than the six classes need), and
    the firmware never reports the other COCO classes.
    """
    keep = list(KEEP_CLASS_IDS)
    n_keep = len(keep)
    tensors = 0

    for node in graph_def.node:
        if node.op != "Const":
            continue
        name = node.name
        if "/ClassPredictor/" in name and ("weights" in name or "biases" in name):
            array = _tensor_value(node)
            if "weights" in name:
                # [1, 1, in_ch, anchors * 91]
                if array.shape[-1] % RAW_CLASSES:
                    continue
                anchors = array.shape[-1] // RAW_CLASSES
                pruned = array.reshape(array.shape[:3] + (anchors, RAW_CLASSES))
                pruned = pruned[..., keep].reshape(
                    array.shape[:3] + (anchors * n_keep,)
                )
            else:
                # [anchors * 91]
                if array.shape[0] % RAW_CLASSES:
                    continue
                anchors = array.shape[0] // RAW_CLASSES
                pruned = array.reshape(anchors, RAW_CLASSES)[:, keep].reshape(-1)
            _set_tensor(node, pruned.astype(array.dtype))
            tensors += 1
        elif name.startswith("BoxPredictor_") and "stack_1" in name:
            array = _tensor_value(node)
            if array.size == 1 and int(array.reshape(-1)[0]) == RAW_CLASSES:
                _set_tensor(node, np.full(array.shape, n_keep, dtype=array.dtype))

    print(f"pruned class tensors: {tensors} -> {n_keep - 1} output classes")


BASE_CELLS = [h * w * (3 if i == 0 else 6)
              for i, (h, w) in enumerate(_grids_for_input(BASE_SIZE))]


def _const_array(node: tf.compat.v1.NodeDef) -> np.ndarray:
    return tf.make_ndarray(node.attr["value"].tensor)


def resize_graph(graph_def: tf.compat.v1.GraphDef, size: int) -> None:
    """Regenerate anchors and per-layer predictor shapes for a new input size.

    The graph's anchors are a meshgrid expression baked for 300x300. Replacing
    the anchor tensor with a constant (validated against the 300x300 values)
    and rewriting the six predictor reshape constants is enough, because every
    convolution in the graph is shape-agnostic.
    """
    grids = _grids_for_input(size)
    # The predictor reshape dimension is cells * anchors-per-cell (3 on the
    # lowest layer, 6 elsewhere), matching the anchor counts.
    cells = [h * w * (3 if i == 0 else 6) for i, (h, w) in enumerate(grids)]
    anchors = _anchors_for_grids(grids).astype(np.float32)
    by_name = {node.name: node for node in graph_def.node}

    reshape = by_name.get("Postprocessor/Reshape")
    if reshape is None:
        raise ValueError("Postprocessor/Reshape missing; unexpected graph")

    anchor_const = tf.compat.v1.NodeDef()
    anchor_const.name = "ssd_anchors_const"
    anchor_const.op = "Const"
    anchor_const.attr["dtype"].type = tf.float32.as_datatype_enum
    anchor_const.attr["value"].tensor.CopyFrom(tf.make_tensor_proto(anchors))
    graph_def.node.extend([anchor_const])
    reshape.input[0] = anchor_const.name

    patched = 0
    for layer, (old, new) in enumerate(zip(BASE_CELLS, cells)):
        for suffix in ("stack/1", "stack_1/1"):
            name = f"BoxPredictor_{layer}/{suffix}"
            node = by_name.get(name)
            if node is None or node.op != "Const":
                raise ValueError(f"{name} missing; unexpected graph")
            array = _const_array(node)
            node.attr["value"].tensor.CopyFrom(
                tf.make_tensor_proto(np.full(array.shape, new,
                                             dtype=array.dtype)))
            if old != new:
                patched += 1

    old_anchors = sum(BASE_CELLS)
    print(f"resized to {size}x{size}: {len(anchors)} anchors "
          f"(was {old_anchors}), {patched} layer shapes")


def prune_graph(frozen_graph: Path,
                input_size: int = BASE_SIZE) -> tf.compat.v1.GraphDef:
    graph_def = tf.compat.v1.GraphDef()
    graph_def.ParseFromString(frozen_graph.read_bytes())
    prune_classes(graph_def)
    if input_size != BASE_SIZE:
        resize_graph(graph_def, input_size)

    # Rewire the normalized input to a fresh placeholder, then discard the
    # preprocessing and NMS branches by extracting only the two raw outputs.
    placeholder = tf.compat.v1.NodeDef()
    placeholder.name = INPUT_NAME
    placeholder.op = "Placeholder"
    placeholder.attr["dtype"].type = tf.float32.as_datatype_enum
    for dim in (1, input_size, input_size, 3):
        placeholder.attr["shape"].shape.dim.add().size = dim

    replaced = 0
    for node in graph_def.node:
        for index, input_name in enumerate(node.input):
            if input_name in ("Preprocessor/sub", "Preprocessor/sub:0"):
                node.input[index] = INPUT_NAME
                replaced += 1
    if replaced == 0:
        raise ValueError("Preprocessor/sub not found; unexpected frozen graph")

    graph_def.node.extend([placeholder])
    graph_def = tf.compat.v1.graph_util.extract_sub_graph(
        graph_def, list(OUTPUT_NAMES)
    )
    print(f"pruned graph: {len(graph_def.node)} nodes")
    return graph_def


def export(frozen_graph: Path, output: Path, samples: int,
           input_size: int = BASE_SIZE) -> None:
    graph_def = prune_graph(frozen_graph, input_size)
    input_shape = (1, input_size, input_size, 3)

    def model_fn(image):
        tf.import_graph_def(
            graph_def, input_map={f"{INPUT_NAME}:0": image}, name=""
        )
        graph = tf.compat.v1.get_default_graph()
        return tuple(
            graph.get_tensor_by_name(f"{name}:0") for name in OUTPUT_NAMES
        )

    wrapped = tf.compat.v1.wrap_function(
        model_fn, [tf.TensorSpec(input_shape, tf.float32)]
    )
    converter = tf.lite.TFLiteConverter.from_concrete_functions(
        [wrapped], wrapped
    )
    converter.optimizations = [tf.lite.Optimize.DEFAULT]

    def representative_dataset():
        # Deterministic calibration matching the validated model-A export.
        rng = np.random.default_rng(0)
        for _ in range(samples):
            image = rng.integers(0, 256, input_shape, dtype=np.uint8)
            yield [image.astype(np.float32) / 128.0 - 1.0]

    converter.representative_dataset = representative_dataset
    converter.target_spec.supported_ops = [tf.lite.OpsSet.TFLITE_BUILTINS_INT8]
    converter.inference_input_type = tf.uint8
    converter.inference_output_type = tf.float32

    model = converter.convert()
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(model)
    print(f"wrote {output}: {len(model)} bytes")
    print(f"sha256 {hashlib.sha256(model).hexdigest()}")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--frozen-graph", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--samples", type=int, default=32)
    parser.add_argument("--input-size", type=int, default=BASE_SIZE,
                        help="square model input; 300 is the validated default")
    args = parser.parse_args()
    if args.samples < 1:
        parser.error("--samples must be positive")
    # 300 (the original SSD size) is not a multiple of 32: the backbone uses
    # SAME padding, so any sensible size works; a wrong prediction fails loudly
    # when the predictor reshapes disagree with the real feature-map size.
    if not 96 <= args.input_size <= 640:
        parser.error("--input-size must be between 96 and 640")
    export(args.frozen_graph, args.output, args.samples, args.input_size)


if __name__ == "__main__":
    main()
