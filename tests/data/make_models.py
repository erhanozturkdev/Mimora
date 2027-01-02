#!/usr/bin/env python3
"""Writes the tiny stand-ins for the RVC networks that the tests use. Needs the `onnx` package.

encoder.onnx  has the input and output shapes of ContentVec but returns zeros.
voice.onnx    has the interface of an exported RVC voice, but simply plays a sine wave at the
              requested pitch. This lets the tests check timing, pitch and seams.
pitch.onnx    has the interface of the pitch network but hears 150 Hz in everything.
"""

from pathlib import Path

import numpy as np
from onnx import TensorProto as T
from onnx import checker, helper, numpy_helper, save

HERE = Path(__file__).parent
RATE = 40000
HOP = RATE // 100


def constant(name, value, dtype):
    return numpy_helper.from_array(np.array(value, dtype=dtype), name)


def write(name, nodes, inputs, outputs, constants, metadata=None):
    graph = helper.make_graph(nodes, name, inputs, outputs, constants)
    model = helper.make_model(graph, opset_imports=[helper.make_opsetid("", 17)], ir_version=8)
    helper.set_model_props(model, metadata or {})
    checker.check_model(model)
    save(model, HERE / f"{name}.onnx")


def tensor(name, dtype, shape):
    return helper.make_tensor_value_info(name, dtype, shape)


node = helper.make_node
write(
    "encoder",
    [
        node("Shape", ["source"], ["shape"], start=2, end=3),
        node("Sub", ["shape", "width"], ["inner"]),
        node("Div", ["inner", "hop"], ["whole"]),
        node("Add", ["whole", "one"], ["steps"]),
        node("Concat", ["one", "steps", "size"], ["out_shape"], axis=0),
        node("ConstantOfShape", ["out_shape"], ["embed"]),
    ],
    [tensor("source", T.FLOAT, [1, 1, "samples"])],
    [tensor("embed", T.FLOAT, [1, "steps", 768])],
    [
        constant("width", [400], np.int64),
        constant("hop", [320], np.int64),
        constant("one", [1], np.int64),
        constant("size", [768], np.int64),
    ],
)

write(
    "voice",
    [
        # Repeat each pitch value for one frame of output samples, then integrate to a phase.
        node("Unsqueeze", ["pitchf", "axis2"], ["column"]),
        node("Expand", ["column", "repeat"], ["wide"]),
        node("Reshape", ["wide", "flat"], ["hz"]),
        node("Mul", ["hz", "to_radians"], ["step"]),
        node("CumSum", ["step", "axis1"], ["phase"]),
        node("Sin", ["phase"], ["sine"]),
        node("Mul", ["sine", "volume"], ["loud"]),
        node("Mul", ["skip", "hop"], ["cut"]),
        node("Reshape", ["cut", "vector"], ["start"]),
        node("Slice", ["loud", "start", "end", "axis1v"], ["kept"]),
        node("Unsqueeze", ["kept", "axis1v"], ["audio"]),
    ],
    [
        tensor("phone", T.FLOAT, [1, "frames", 768]),
        tensor("phone_lengths", T.INT64, [1]),
        tensor("pitch", T.INT64, [1, "frames"]),
        tensor("pitchf", T.FLOAT, [1, "frames"]),
        tensor("ds", T.INT64, [1]),
        tensor("rnd", T.FLOAT, [1, 192, "frames"]),
        tensor("skip", T.INT64, []),
    ],
    [tensor("audio", T.FLOAT, [1, 1, "samples"])],
    [
        constant("axis2", [2], np.int64),
        constant("repeat", [1, 1, HOP], np.int64),
        constant("flat", [1, -1], np.int64),
        constant("to_radians", 2 * np.pi / RATE, np.float32),
        constant("axis1", 1, np.int64),
        constant("volume", 0.5, np.float32),
        constant("hop", HOP, np.int64),
        constant("vector", [1], np.int64),
        constant("end", [2**31 - 1], np.int64),
        constant("axis1v", [1], np.int64),
    ],
    {"mimora.sample_rate": str(RATE)},
)

write(
    "pitch",
    [
        node("Shape", ["audio"], ["shape"]),
        node("Div", ["shape", "hop"], ["out_shape"]),
        node("Expand", ["hz", "out_shape"], ["f0"]),
    ],
    [tensor("audio", T.FLOAT, [1, "samples"])],
    [tensor("f0", T.FLOAT, [1, "frames"])],
    [constant("hop", [1, 160], np.int64), constant("hz", [[150.0]], np.float32)],
)
