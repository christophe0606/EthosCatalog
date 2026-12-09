# RetinaFace source and model terms

The model implementation in [model.py](model.py) adapts Serengil's PyTorch
implementation at commit `1984ad33047f1457df7e8db1ed9013cc5690449d`,
copyright 2019 Sefik Ilkin Serengil. The [MIT license](LICENSE.MIT.txt)
applies to the adapted implementation. [Source implementation](https://github.com/serengil/retinaface/blob/1984ad33047f1457df7e8db1ed9013cc5690449d/retinaface/model/retinaface_pth_model.py)

The canonical checkpoint is `retinaface.h5` from the release used by
Serengil's TensorFlow loader. Its SHA-256 is
`ecb2393a89da3dd3d6796ad86660e298f62a0c8ae7578d92eb6af14e0bb93adf`.
The upstream PyTorch checkpoint `retinaface.pth` from the same release
has SHA-256 `89a3b1eb5366829ea72e8cd4a935b7131920c65787cef68f19466c2a853ddbf7`.
[Release](https://github.com/serengil/deepface_models/releases/tag/v1.0)

Serengil identifies the pretrained weights as those of Stanislas Bertrand's
TensorFlow reimplementation of InsightFace RetinaFace. Treat these weights and
derived model files as **noncommercial research only** under the original
checkpoint terms. The source code license applies separately.
[Serengil provenance](https://github.com/serengil/retinaface#retinaface)
· [TensorFlow reimplementation](https://github.com/StanislasBertrand/RetinaFace-tf2)
· [InsightFace license](https://github.com/deepinsight/insightface#license)

The host calibration and comparison scripts read three pinned upstream
reference photos from a local asset directory. The project uses the SDS
portrait separately for held-out checks.
