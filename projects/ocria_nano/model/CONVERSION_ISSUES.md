# OCRia-nano conversion issues

## Direct recognizer QDQ delegation

The pinned Latin recognizer uses ONNX uint8 activation codes and per-channel
int8 weights. The direct PyTorch translation preserves its quantization
ranges by offsetting the activation codes and zero points by -128. It matched
the ONNX argmax at all 480 holdout timesteps. ExecuTorch 1.6 emitted zero
Ethos-U delegates for this translated recognizer while compiling a delegate
for the accompanying detector. The shared exporter rejected the combined
artifact with `No Ethos-U delegate was generated for methods: ['recognize']`.
The trace identifies the rejection at method granularity.

The conversion therefore uses a new PT2E quantization pass for the deployable
recognizer variants. That pass starts from the pinned weights dequantized to
float32 and restores the ReLU lower bounds encoded by zero-point-zero ONNX
activation quantizers. The direct QDQ translation remains the independent
PyTorch parity reference. Local evidence from this attempt is in
`out/native_qdq_probe.log` and `out/native_qdq_parity.json`.

## Host graph conversion

The recognizer's dynamic shape arithmetic builds QKV slices and attention
views. The converter evaluates that integer arithmetic at the fixed input
width and keeps the resulting tensor slices and views in the graph. A direct
NumPy subtraction of int32 bias zero points otherwise promoted dequantized
bias tensors to float64 and failed the float32 convolution. The converter
explicitly evaluates ONNX constant dequantization in float32.

## A16W8 detector scratch at 320x320

Vela 5.2 reports 6,400.67 KiB of SRAM for the A16W8 detector delegate under
`Ethos_U85_SRAM_OSPI` and `Shared_Sram`. One E8 SRAM bank has 4 MiB.
The deployable high-accuracy variant keeps the detector at A8W8 and uses
A16W8 for the smaller recognizer. All deployed methods retain the same fixed
resolution and crop width.
