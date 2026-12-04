#!/usr/bin/env python3
"""Export the TFLM SSD-MobileNetV1 graph with full-integer quantization.

The TF1 frozen graph is pruned before preprocessing/NMS. The exported model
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
INPUT_SHAPE = (1, 300, 300, 3)


def prune_graph(frozen_graph: Path) -> tf.compat.v1.GraphDef:
    graph_def = tf.compat.v1.GraphDef()
    graph_def.ParseFromString(frozen_graph.read_bytes())

    # Rewire the normalized input to a fresh placeholder, then discard the
    # preprocessing and NMS branches by extracting only the two raw outputs.
    placeholder = tf.compat.v1.NodeDef()
    placeholder.name = INPUT_NAME
    placeholder.op = "Placeholder"
    placeholder.attr["dtype"].type = tf.float32.as_datatype_enum
    for dim in INPUT_SHAPE:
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


def export(frozen_graph: Path, output: Path, samples: int) -> None:
    graph_def = prune_graph(frozen_graph)

    def model_fn(image):
        tf.import_graph_def(
            graph_def, input_map={f"{INPUT_NAME}:0": image}, name=""
        )
        graph = tf.compat.v1.get_default_graph()
        return tuple(
            graph.get_tensor_by_name(f"{name}:0") for name in OUTPUT_NAMES
        )

    wrapped = tf.compat.v1.wrap_function(
        model_fn, [tf.TensorSpec(INPUT_SHAPE, tf.float32)]
    )
    converter = tf.lite.TFLiteConverter.from_concrete_functions(
        [wrapped], wrapped
    )
    converter.optimizations = [tf.lite.Optimize.DEFAULT]

    def representative_dataset():
        # Deterministic calibration matching the validated model-A export.
        rng = np.random.default_rng(0)
        for _ in range(samples):
            image = rng.integers(0, 256, INPUT_SHAPE, dtype=np.uint8)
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
    args = parser.parse_args()
    if args.samples < 1:
        parser.error("--samples must be positive")
    export(args.frozen_graph, args.output, args.samples)


if __name__ == "__main__":
    main()
