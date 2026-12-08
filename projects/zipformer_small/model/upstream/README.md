# Icefall inference sources

These Apache-2.0 files come from Icefall commit `6e15e85cd0792f89d64907dc31226f3d54ccecea`. The relative paths below start at the Icefall repository root. The original copyright notices and license are included. [Icefall at the pinned revision](https://github.com/k2-fsa/icefall/tree/6e15e85cd0792f89d64907dc31226f3d54ccecea)

- `zipformer.py` comes from `egs/librispeech/ASR/pruned_transducer_stateless7_streaming`.
- `decoder.py`, `joiner.py`, `scaling.py` and `scaling_converter.py` come from `egs/librispeech/ASR/pruned_transducer_stateless7`.
- `encoder_interface.py` comes from `egs/librispeech/ASR/transducer_stateless`.

The parent model directory supplies the `icefall.utils` facade used by the imported modules. It keeps the two upstream mask helpers and uses PyTorch’s native autocast API. The six modules in this directory retain their original contents.
