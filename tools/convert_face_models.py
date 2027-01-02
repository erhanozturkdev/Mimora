#!/usr/bin/env python3
"""Turns MediaPipe's face model into the files that Mimora loads.

Both downloads are from Google, under the Apache License 2.0:

    https://storage.googleapis.com/mediapipe-models/face_landmarker/face_landmarker/float16/1/face_landmarker.task
    https://github.com/google-ai-edge/mediapipe/blob/master/mediapipe/modules/face_geometry/data/canonical_face_model.obj

    pip install numpy onnx
    python convert_face_models.py face_landmarker.task canonical_face_model.obj

Writes assets/face/*.onnx and src/face/face_mesh_data.inc.
"""

import argparse
import struct
import zipfile
from pathlib import Path

import numpy as np
import onnx
from onnx import TensorProto, helper, numpy_helper

ROOT = Path(__file__).resolve().parent.parent


class Table:
    """A FlatBuffers table; fields are read by their number in TensorFlow Lite's schema."""

    def __init__(self, data, position):
        self.data, self.position = data, position
        self.fields = position - struct.unpack_from("<i", data, position)[0]
        self.size = struct.unpack_from("<H", data, self.fields)[0]

    def offset(self, field):
        at = 4 + 2 * field
        return struct.unpack_from("<H", self.data, self.fields + at)[0] if at < self.size else 0

    def value(self, field, kind="i", default=0):
        offset = self.offset(field)
        return struct.unpack_from("<" + kind, self.data, self.position + offset)[0] if offset else default

    def target(self, field):
        offset = self.offset(field)
        if not offset:
            return None
        at = self.position + offset
        return at + struct.unpack_from("<I", self.data, at)[0]

    def table(self, field):
        at = self.target(field)
        return Table(self.data, at) if at else None

    def text(self, field):
        return self.array(field, "u1").tobytes().decode()

    def array(self, field, kind):
        at = self.target(field)
        if not at:
            return np.zeros(0, "<" + kind)
        return np.frombuffer(self.data, "<" + kind, struct.unpack_from("<I", self.data, at)[0], at + 4)

    def tables(self, field):
        at = self.target(field)
        if not at:
            return []
        places = [at + 4 + 4 * i for i in range(struct.unpack_from("<I", self.data, at)[0])]
        return [Table(self.data, p + struct.unpack_from("<I", self.data, p)[0]) for p in places]


TYPES = {0: np.float32, 1: np.float16, 2: np.int32}
ADD, CONCAT, CONV, DEPTHWISE, DEQUANTIZE = 0, 2, 3, 4, 6
SIGMOID, MAX_POOL, RELU, RESHAPE, PAD, PRELU = 14, 17, 19, 22, 34, 54
MUL, TRANSPOSE, MEAN, STRIDED_SLICE, SUM = 18, 39, 40, 45, 74
SIMPLE = {41: "Sub", 42: "Div", 59: "Neg", 75: "Sqrt"}
RSQRT, SQUARED_DIFFERENCE = 76, 99


def convert(data, output):
    model = Table(data, struct.unpack_from("<I", data, 0)[0])
    buffers = model.tables(4)
    codes = [max(c.value(0, "b"), c.value(3)) for c in model.tables(1)]
    (graph,) = model.tables(2)
    shapes, names, constants = [], [], {}
    for i, tensor in enumerate(graph.tables(0)):
        shapes.append([int(x) for x in tensor.array(0, "i4")])
        names.append(tensor.text(3))
        raw = buffers[tensor.value(2, "I")].array(0, "u1")
        if len(raw):
            kind = TYPES[tensor.value(1, "b")]
            constants[i] = np.frombuffer(raw.tobytes(), kind).reshape(shapes[i])

    start = int(graph.array(1, "i4")[0])
    # Pictures are turned to ONNX's order of axes. The network for expressions gets a list of
    # points, turns its axes itself, and is kept as it is.
    picture = len(shapes[start]) == 4
    nodes, weights = [], []

    def fresh():
        return f"n{len(nodes)}_{len(weights)}"

    def add(kind, inputs, result, **options):
        nodes.append(helper.make_node(kind, inputs, [result], **options))
        return result

    def constant(value):
        name = f"w{len(weights)}"
        weights.append(numpy_helper.from_array(np.ascontiguousarray(value), name))
        # Weights stay in half precision, which halves the file; they are widened on loading.
        if value.dtype == np.float16:
            return add("Cast", [name], name + "f", to=TensorProto.FLOAT)
        return name

    def activated(kind, inputs, result, activation, **options):
        if activation == 0:
            add(kind, inputs, result, **options)
        elif activation == 1:
            add("Relu", [add(kind, inputs, fresh(), **options)], result)
        else:
            raise SystemExit(f"Activation {activation} is not supported")

    padding = {0: "SAME_UPPER", 1: "VALID"}
    for operator in graph.tables(3):
        code = codes[operator.value(0, "I")]
        inputs = [int(x) for x in operator.array(1, "i4")]
        result = int(operator.array(2, "i4")[0])
        options = operator.table(4)
        source, target = f"t{inputs[0]}", f"t{result}"

        def value(i):
            return constant(constants[i]) if i in constants else f"t{i}"

        if code == DEQUANTIZE:
            constants[result] = constants[inputs[0]]
        elif code == CONV and not picture:
            weight = constants[inputs[1]]
            if weight.shape[1:3] != (1, 1):
                raise SystemExit("Only convolutions of one point are supported here")
            product = add("MatMul", [source, constant(weight[:, 0, 0].T)], fresh())
            activated("Add", [product, constant(constants[inputs[2]])], target, options.value(3, "b"))
        elif code in (CONV, DEPTHWISE):
            depthwise = code == DEPTHWISE
            weight = constants[inputs[1]].transpose((3, 0, 1, 2) if depthwise else (0, 3, 1, 2))
            activated(
                "Conv",
                [source, constant(weight), constant(constants[inputs[2]])],
                target,
                options.value(4 if depthwise else 3, "b"),
                auto_pad=padding[options.value(0, "b")],
                strides=[options.value(2), options.value(1)],
                group=weight.shape[0] if depthwise else 1,
            )
        elif code == ADD:
            activated("Add", [value(i) for i in inputs], target, options.value(0, "b"))
        elif code == MUL:
            activated("Mul", [value(i) for i in inputs], target, options.value(0, "b"))
        elif code in SIMPLE:
            add(SIMPLE[code], [value(i) for i in inputs], target)
        elif code == RSQRT:
            add("Reciprocal", [add("Sqrt", [source], fresh())], target)
        elif code == SQUARED_DIFFERENCE:
            difference = add("Sub", [value(i) for i in inputs], fresh())
            add("Mul", [difference, difference], target)
        elif code == TRANSPOSE:
            add("Transpose", [source], target, perm=[int(x) for x in constants[inputs[1]]])
        elif code == MEAN:
            axes = [int(x) for x in constants[inputs[1]].reshape(-1)]
            add("ReduceMean", [source], target, axes=axes, keepdims=options.value(0, "b"))
        elif code == SUM:
            axes = constants[inputs[1]].reshape(-1).astype(np.int64)
            add("ReduceSum", [source, constant(axes)], target, keepdims=options.value(0, "b"))
        elif code == STRIDED_SLICE:
            begin, end, step = (constants[i].astype(np.int64) for i in inputs[1:])
            if options.value(2) or options.value(3) or (step != 1).any():
                raise SystemExit("This way of slicing is not supported")
            shrink = options.value(4)
            for axis in range(len(begin)):
                if options.value(0) >> axis & 1:
                    begin[axis] = 0
                if options.value(1) >> axis & 1:
                    end[axis] = shapes[inputs[0]][axis]
                if shrink >> axis & 1:
                    end[axis] = begin[axis] + 1
            source = add("Slice", [source, constant(begin), constant(end)], fresh())
            add("Reshape", [source, constant(np.array(shapes[result], np.int64))], target)
        elif code == MAX_POOL:
            add("MaxPool", [source], target, auto_pad=padding[options.value(0, "b")],
                strides=[options.value(2), options.value(1)],
                kernel_shape=[options.value(4), options.value(3)])
        elif code == RELU:
            add("Relu", [source], target)
        elif code == PRELU:
            add("PRelu", [source, constant(constants[inputs[1]].reshape(-1, 1, 1))], target)
        elif code == SIGMOID:
            add("Sigmoid", [source], target)
        elif code == PAD:
            pads = constants[inputs[1]][[0, 3, 1, 2]].T.reshape(-1).astype(np.int64)
            add("Pad", [source, constant(pads)], target)
        elif code == RESHAPE:
            if picture and len(shapes[inputs[0]]) == 4:
                source = add("Transpose", [source], fresh(), perm=[0, 2, 3, 1])
            add("Reshape", [source, constant(np.array(shapes[result], np.int64))], target)
        elif code == CONCAT:
            add("Concat", [value(i) for i in inputs], target, axis=options.value(0))
        else:
            raise SystemExit(f"Operation {code} is not supported")

    if picture:
        entrance = helper.make_node("Transpose", ["input"], [f"t{start}"], perm=[0, 3, 1, 2])
    else:
        entrance = helper.make_node("Identity", ["input"], [f"t{start}"])
    nodes.insert(0, entrance)
    outputs = []
    for i in graph.array(2, "i4"):
        add("Flatten", [f"t{i}"], names[i], axis=min(1, len(shapes[i]) - 1))
        shape = [1, int(np.prod(shapes[i]))]
        outputs.append(helper.make_tensor_value_info(names[i], TensorProto.FLOAT, shape))
    entry = helper.make_tensor_value_info("input", TensorProto.FLOAT, shapes[start])
    result = helper.make_model(
        helper.make_graph(nodes, output.stem, [entry], outputs, weights),
        opset_imports=[helper.make_opsetid("", 17)],
        ir_version=9,
        doc_string="MediaPipe Face Landmarker, Google, Apache License 2.0, converted to ONNX",
    )
    onnx.checker.check_model(result, full_check=True)
    onnx.save(result, output)
    print(f"Wrote {output}")


def write_mesh(lines, output):
    points, places, triangles = [], [], []
    for kind, *values in (line.split() for line in lines if line.strip()):
        if kind == "v":
            points.append([float(v) for v in values])
        elif kind == "vt":
            places.append([float(v) for v in values[:2]])
        elif kind == "f":
            triangles.append([[int(n) - 1 for n in v.split("/")[:2]] for v in values])
    texture = {point: places[place] for triangle in triangles for point, place in triangle}
    with open(output, "w", newline="\n") as file:
        file.write("// clang-format off\nconstexpr float kVertices[][5] = {\n")
        for i, (x, y, z) in enumerate(points):
            u, v = texture[i]
            # Pictures have their y downwards and their z away from the camera.
            file.write(f"{{{x:.5f}f,{-y:.5f}f,{-z:.5f}f,{u:.6f}f,{1 - v:.6f}f}},\n")
        file.write("};\nconstexpr int kTriangles[][3] = {\n")
        for triangle in triangles:
            file.write("{" + ",".join(str(point) for point, _ in triangle) + "},\n")
        file.write("};\n")
    print(f"Wrote {output}")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("model", type=Path, help="face_landmarker.task")
    parser.add_argument("mesh", type=Path, help="canonical_face_model.obj")
    args = parser.parse_args()
    folder = ROOT / "assets" / "face"
    folder.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(args.model) as bundle:
        convert(bundle.read("face_detector.tflite"), folder / "face_detector.onnx")
        convert(bundle.read("face_landmarks_detector.tflite"), folder / "face_landmarks.onnx")
        convert(bundle.read("face_blendshapes.tflite"), folder / "face_blendshapes.onnx")
    write_mesh(args.mesh.read_text().splitlines(), ROOT / "src" / "face" / "face_mesh_data.inc")


if __name__ == "__main__":
    main()
