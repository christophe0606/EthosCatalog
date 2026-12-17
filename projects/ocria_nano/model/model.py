# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Translate the pinned OCRia-nano detector and Latin recognizer to fixed PyTorch graphs."""

from pathlib import Path

import numpy as np
import onnx
import torch
from onnx import helper, numpy_helper
from torch import fx, nn
from torch.nn import functional as F
from fetch_assets import ASSETS, verify

PROJECT = Path(__file__).resolve().parents[1]
OUT = PROJECT / "out"
MODELS = {
    "detect": ("det.onnx", (1, 3, 320, 320)),
    "recognize": ("rec_latin.onnx", (1, 1, 48, 320)),
}
LOGITS = "/m/head/Conv_output_0_DequantizeLinear_Output"


class FixedGraph:
    """Record tensor operations and evaluate the ONNX shape expressions at conversion time."""

    def __init__(self, graph, example):
        self.graph = fx.Graph()
        self.root = nn.Module()
        self.values = {i.name: numpy_helper.to_array(i).copy() for i in graph.initializer}
        self.quantized_constants = {}
        input_name = graph.input[0].name
        self.values[input_name] = self.graph.placeholder(input_name)
        self.samples = {self.values[input_name]: example}

    def tensor(self, value):
        if not isinstance(value, (np.ndarray, np.generic)):
            return value
        name = f"constant_{len(self.root._buffers)}"
        self.root.register_buffer(name, torch.from_numpy(np.array(value, copy=True)))
        result = self.graph.get_attr(name)
        self.samples[result] = getattr(self.root, name)
        return result

    def sample(self, value):
        return self.samples[value] if isinstance(value, fx.Node) else value

    def call(self, op, *args):
        node = self.graph.call_function(op, args)
        self.samples[node] = op(*fx.map_arg(args, self.sample))
        return node

    def translate(self, node, native_quantization):
        op = node.op_type
        attrs = {a.name: helper.get_attribute_value(a) for a in node.attribute}
        inputs = [self.values[i] if i else None for i in node.input]
        x = inputs[0] if inputs else None
        emit = self.call
        if op == "Constant":
            return numpy_helper.to_array(attrs["value"])
        if op == "Shape":
            return np.array(self.sample(x).shape, dtype=np.int64)[attrs.get("start", 0):attrs.get("end")]
        if op == "Gather":
            return np.take(x, inputs[1], axis=attrs.get("axis", 0))
        if op == "Slice":
            _, starts, ends, *optional = inputs
            axes = optional[0] if optional and optional[0] is not None else range(len(starts))
            axes = [int(axis) % self.sample(x).ndim for axis in axes]
            steps = optional[1] if len(optional) > 1 and optional[1] is not None else [1] * len(axes)
            for axis, start, end, step in zip(axes, starts, ends, steps, strict=True):
                selection = slice(int(start), int(end), int(step))
                if isinstance(x, np.ndarray):
                    slices = [slice(None)] * x.ndim
                    slices[axis] = selection
                    x = x[tuple(slices)]
                else:
                    x = emit(torch.ops.aten.slice.Tensor, x, axis, selection.start, selection.stop,
                             selection.step)
            return x
        if op == "Reshape":
            shape = tuple(int(d) or self.sample(x).shape[i] for i, d in enumerate(inputs[1]))
            if isinstance(x, np.ndarray):
                return np.reshape(x, shape)
            return emit(torch.reshape, x, shape)
        if op == "Concat":
            axis = attrs["axis"]
            if all(isinstance(i, np.ndarray) for i in inputs):
                return np.concatenate(inputs, axis)
            return emit(torch.cat, tuple(inputs), axis)
        if op in {"QuantizeLinear", "DequantizeLinear"}:
            if native_quantization and op == "DequantizeLinear" and isinstance(x, np.ndarray):
                self.quantized_constants[node.output[0]] = (*inputs, attrs.get("axis", 1))
            return self.qdq(op, inputs, attrs, native_quantization)
        if op == "Conv":
            bias = self.tensor(inputs[2]) if len(inputs) > 2 else None
            stride, dilation = tuple(attrs["strides"]), tuple(attrs["dilations"])
            pad, group = tuple(attrs["pads"]), attrs["group"]
            assert pad[:len(stride)] == pad[len(stride):]
            weight = self.conv_weight(node.input[1], inputs[1], len(stride) == 1)
            if len(stride) == 1:
                # Express temporal convolution as Conv2d with height one.
                result = emit(F.conv2d, emit(torch.unsqueeze, x, 2), weight,
                              bias, (1, *stride), (0, pad[0]), (1, *dilation), group)
                return emit(torch.squeeze, result, 2)
            return emit(F.conv2d, x, weight, bias, stride, pad[:2], dilation, group)
        if op == "BatchNormalization":
            gain, bias, mean, variance = inputs[1:]
            factor = gain / np.sqrt(variance + attrs["epsilon"])
            # Fixed batch normalization is an affine channel transform.
            return emit(torch.add, emit(torch.mul, x, self.tensor(factor[None, :, None])),
                        self.tensor((bias - mean * factor)[None, :, None]))
        if op == "Resize":
            assert attrs["coordinate_transformation_mode"] == b"asymmetric"
            assert attrs["nearest_mode"] == b"floor" and attrs["mode"] == b"nearest"
            scale = tuple(float(i) for i in inputs[2][2:])
            return emit(torch.ops.aten.upsample_nearest2d.vec, x, None, scale)
        if op == "ReduceSum":
            return emit(torch.sum, x, tuple(int(i) for i in inputs[1]), bool(attrs["keepdims"]))
        if op == "ReduceMean":
            return emit(torch.mean, x, tuple(attrs["axes"]), bool(attrs["keepdims"]))
        if op == "Transpose":
            return emit(torch.permute, x, tuple(attrs["perm"]))
        if op == "Softmax":
            return emit(torch.softmax, x, attrs["axis"])
        if op == "Div":
            # The pinned recognizer divides a positive packed QKV channel count into thirds.
            assert isinstance(x, np.ndarray) and np.issubdtype(x.dtype, np.integer) and np.all(x >= 0)
            return np.floor_divide(x, inputs[1])
        binary = {"Add": torch.add, "Mul": torch.mul, "MatMul": torch.matmul}
        if op in binary:
            constant_binary = {"Add": np.add, "Mul": np.multiply}
            if op in constant_binary and all(isinstance(i, np.ndarray) for i in inputs):
                return constant_binary[op](*inputs)
            return emit(binary[op], *(self.tensor(i) for i in inputs))
        unary = {"Relu": torch.relu, "Sigmoid": torch.sigmoid}
        if op in unary:
            return emit(unary[op], x)
        raise ValueError(f"Unsupported OCRia operation {op}: {node.name}")

    def conv_weight(self, name, real, temporal):
        params = self.quantized_constants.get(name)
        if params is None:
            return self.tensor(np.expand_dims(real, 2) if temporal else real)
        weight, scale, zero, axis = params
        assert weight.dtype == np.int8 and axis == 0
        if temporal:
            weight = np.expand_dims(weight, 2)
        return self.call(torch.ops.quantized_decomposed.dequantize_per_channel.default,
                         self.tensor(weight), self.tensor(scale), self.tensor(zero.astype(np.int64)),
                         axis, -128, 127, torch.int8)

    def qdq(self, op, inputs, attrs, native_quantization):
        x, scale, zero = inputs
        if isinstance(x, np.ndarray):
            assert op == "DequantizeLinear"
            if scale.size > 1:
                shape = [1] * x.ndim
                shape[attrs.get("axis", 1)] = scale.size
                scale, zero = scale.reshape(shape), zero.reshape(shape)
            else:
                scale, zero = scale.item(), zero.item()
            return np.subtract(x, zero, dtype=np.float32) * np.asarray(scale, dtype=np.float32)
        assert scale.ndim == 0 and zero.dtype == np.uint8
        if not native_quantization:
            if op == "QuantizeLinear" and int(zero) == 0:
                return self.call(torch.relu, x)
            return x
        # Translating the unsigned activation code by -128 preserves the real value.
        qdq_op = getattr(torch.ops.quantized_decomposed, op.replace("Linear", "").lower() + "_per_tensor")
        return self.call(qdq_op.default, x, float(scale), int(zero) - 128, -128, 127, torch.int8)


def load_model(method, native_quantization=True):
    """Build the fixed method. The recognizer exports head scores for on-board CTC."""
    import executorch.kernels.quantized  # noqa: F401
    import torchao.quantization.pt2e.quantize_pt2e  # noqa: F401

    filename, shape = MODELS[method]
    source = onnx.load(verify(filename)).graph
    converted = FixedGraph(source, torch.zeros(shape))
    output = "prob" if method == "detect" else LOGITS
    for node in source.node:
        assert not node.domain and len(node.output) == 1
        name = node.output[0]
        converted.values[name] = converted.translate(node, native_quantization)
        if name == output:
            break
    converted.graph.output(converted.values[output])
    converted.graph.eliminate_dead_code()
    return fx.GraphModule(converted.root, converted.graph).eval()
