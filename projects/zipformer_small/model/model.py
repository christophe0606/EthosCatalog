# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Fixed-shape inference entry points for the Icefall streaming transducer."""

import hashlib
from pathlib import Path
import sys

import torch
from torch import nn

from fetch_assets import CHECKPOINT_SHA256

MODEL_DIR = Path(__file__).resolve().parent
UPSTREAM = MODEL_DIR / "upstream"
# Icefall's inference-only recipe files use sibling imports.
sys.path.insert(0, str(UPSTREAM))
try:
    from decoder import Decoder
    from joiner import Joiner
    from scaling_converter import convert_scaled_to_non_scaled
    from zipformer import Zipformer
finally:
    sys.path.remove(str(UPSTREAM))

FEATURE_BINS = 80
FEATURE_HOP = 32
FEATURE_WINDOW = 39
ENCODER_DIM = 256
PREDICTOR_DIM = 512
JOINER_DIM = 512
OUTPUT_FRAMES = 8
CONTEXT_SIZE = 2
VOCAB_SIZE = 500
BLANK_ID = 0


class StreamingEncoder(nn.Module):
    """Expose one fixed chunk and the recurrent state of its five stacks."""

    def __init__(self, encoder):
        super().__init__()
        self.encoder = encoder

    def initial_state(self):
        return tuple(self.encoder.get_init_state())

    def forward(self, features, *state):
        # The fixed window has no padding, so output length is always eight.
        # Follow Icefall streaming_forward without its variable-length assertion.
        encoder = self.encoder
        stack_count = encoder.num_encoders
        encoded = encoder.encoder_embed(features).transpose(0, 1)
        stack_outputs = []
        updated_states = []
        for index, (stack, skip) in enumerate(zip(encoder.encoders, encoder.skip_modules)):
            skip_index = encoder.skip_layers[index]
            if skip_index is not None:
                encoded = skip(stack_outputs[skip_index], encoded)
            stack_state = state[index::stack_count]
            encoded, *updated = stack.streaming_forward(encoded, *stack_state)
            stack_outputs.append(encoded)
            updated_states.append(updated)
        encoded = encoder.downsample_output(encoded).transpose(0, 1)
        # Group by cache kind first, then by encoder stack as in Icefall.
        return (encoded, *(value for group in zip(*updated_states) for value in group))


class StatelessPredictor(nn.Module):
    def __init__(self, decoder):
        super().__init__()
        self.decoder = decoder

    def forward(self, tokens):
        return self.decoder(tokens, need_pad=False).squeeze(1)


def _load_component(module, state, name):
    prefix = name + "."
    module.load_state_dict({key.removeprefix(prefix): value for key, value in state.items()
                            if key.startswith(prefix)}, strict=True)
    return module.eval()


def load_model(checkpoint_path):
    """Instantiate all trained inference weights from the pinned checkpoint."""
    with Path(checkpoint_path).open("rb") as checkpoint:
        if hashlib.file_digest(checkpoint, "sha256").hexdigest() != CHECKPOINT_SHA256:
            raise ValueError("The Zipformer checkpoint hash does not match its pinned revision")
        checkpoint.seek(0)
        state = torch.load(checkpoint, map_location="cpu", weights_only=True)["model"]
    encoder = Zipformer(
        num_features=FEATURE_BINS,
        output_downsampling_factor=2,
        encoder_dims=(ENCODER_DIM,) * 5,
        attention_dim=(192,) * 5,
        encoder_unmasked_dims=(192,) * 5,
        zipformer_downsampling_factors=(1, 2, 4, 8, 2),
        nhead=(8,) * 5,
        feedforward_dim=(768,) * 5,
        num_encoder_layers=(2,) * 5,
        cnn_module_kernels=(31,) * 5,
        num_left_chunks=4,
        decode_chunk_size=FEATURE_HOP // 2,
    )
    _load_component(encoder, state, "encoder")
    convert_scaled_to_non_scaled(encoder, inplace=True)
    decoder = Decoder(VOCAB_SIZE, PREDICTOR_DIM, BLANK_ID, CONTEXT_SIZE)
    joiner = Joiner(ENCODER_DIM, PREDICTOR_DIM, JOINER_DIM, VOCAB_SIZE)
    return {
        "encoder": StreamingEncoder(encoder).eval(),
        "predictor": StatelessPredictor(_load_component(decoder, state, "decoder")).eval(),
        "joiner": _load_component(joiner, state, "joiner"),
    }


def example_inputs(model):
    return {
        "encoder": (torch.zeros(1, FEATURE_WINDOW, FEATURE_BINS), *model["encoder"].initial_state()),
        "predictor": (torch.zeros(1, CONTEXT_SIZE, dtype=torch.int32),),
        "joiner": (torch.zeros(1, ENCODER_DIM), torch.zeros(1, PREDICTOR_DIM)),
    }
