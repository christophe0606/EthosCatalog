# RetinaFace MobileNet source and model terms

The detector is adapted from [biubug6/Pytorch_Retinaface](https://github.com/biubug6/Pytorch_Retinaface).
The [MIT license notice](LICENSE.MIT.txt) accompanies the adapted model code.

The checkpoint is `mobilenet0.25_Final.pth`, the first download in the
[kingardor/retinaface-onnx weight script](https://github.com/kingardor/retinaface-onnx/blob/main/weights/download-weights.sh).
Its SHA-256 is `2979b33ffafda5d74b6948cd7a5b9a7a62f62b949cef24e95fd15d2883a65220`.
The source checkpoint is 1,789,735 bytes and contains 426,608 FP32 parameters.
The public download does not specify separate checkpoint licensing terms.
The code license and detector checkpoint provenance are documented separately.

The published model was trained using WIDER FACE face boxes and five-point
landmark annotations. The upstream PyTorch implementation reports 88.67%,
86.87%, and 80.99% average precision on WIDER FACE validation Easy, Medium,
and Hard, respectively, with its evaluation resize and settings. The port's
320×320 firmware and conversion checks use different inputs and operating
conditions. [Upstream model and evaluation](https://github.com/biubug6/Pytorch_Retinaface#evaluation)
