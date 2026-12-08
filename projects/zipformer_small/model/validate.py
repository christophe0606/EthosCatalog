# Copyright 2026 Arm Limited and/or its affiliates.
# SPDX-License-Identifier: Apache-2.0
"""Streaming greedy decoding and speech parity against the Icefall release."""

import argparse
from dataclasses import dataclass
import json
from pathlib import Path
from collections import defaultdict

import sentencepiece
import torch

from model import BLANK_ID, CONTEXT_SIZE, FEATURE_WINDOW, MODEL_DIR, OUTPUT_FRAMES, load_model
from speech import CALIBRATION, HOLDOUT, load_clips, load_continuous, load_transcripts


@dataclass
class Error:
    maximum: float = 0.0
    squares: float = 0.0
    count: int = 0

    def add(self, actual, expected):
        difference = actual.float() - expected.float()
        if not torch.isfinite(difference).all():
            raise ValueError("A converted method returned a nonfinite result")
        self.maximum = max(self.maximum, difference.abs().max().item())
        self.squares += difference.square().sum().item()
        self.count += difference.numel()

    def metrics(self):
        return {"max_absolute": self.maximum, "rmse": (self.squares / self.count) ** 0.5}


def decode(methods, features, state, call=None):
    if call is None:
        call = lambda name, *args: methods[name](*args)
    tokens = [BLANK_ID] * CONTEXT_SIZE
    predictor = call("predictor", torch.tensor([tokens], dtype=torch.int32))
    for window in features:
        encoded, *state = call("encoder", window, *state)
        for index in range(OUTPUT_FRAMES):
            logits = call("joiner", encoded[:, index], predictor)
            token = int(logits.argmax(dim=-1).item())
            if token != BLANK_ID:
                tokens.append(token)
                context = torch.tensor([tokens[-CONTEXT_SIZE:]], dtype=torch.int32)
                predictor = call("predictor", context)
    return tokens[CONTEXT_SIZE:]


def word_edits(expected, actual):
    expected, actual = expected.split(), actual.split()
    previous = list(range(len(actual) + 1))
    for row, word in enumerate(expected, 1):
        current = [row]
        for column, prediction in enumerate(actual, 1):
            current.append(min(previous[column] + 1, current[column - 1] + 1,
                               previous[column - 1] + (word != prediction)))
        previous = current
    return previous[-1], len(expected)


def traced_methods(assets):
    encoder, decoder, joiner = [
        torch.jit.load(str(assets / f"{name}_jit_trace.pt"), map_location="cpu").eval()
        for name in ("encoder", "decoder", "joiner")
    ]
    length = torch.tensor([FEATURE_WINDOW], dtype=torch.int32)

    def encode(features, *state):
        output, _, updated = encoder(features, length, list(state))
        return output, *updated

    def predict(tokens):
        return decoder(tokens, torch.tensor([False])).squeeze(1)

    return {"encoder": encode, "predictor": predict, "joiner": joiner}


def cached_methods(directory):
    import executorch.exir.passes.dim_order_ops_registry  # noqa: F401
    import torchao.quantization.pt2e.quantize_pt2e  # noqa: F401

    return {
        name: torch.export.load(directory / f"{name}.pt2").module(check_guards=False)
        for name in ("encoder", "predictor", "joiner")
    }


def compare(candidate, reference, clips, transcript, tokenizer, initial_state):
    """Measure tensor errors on reference inputs and decode actual state feedback."""
    errors = defaultdict(Error)
    utterances = {}

    def evaluate(name, *inputs):
        expected = reference[name](*inputs)
        actual = candidate[name](*inputs)
        if name == "encoder":
            errors[name].add(actual[0], expected[0])
            for cache, reference_cache in zip(actual[1:], expected[1:], strict=True):
                errors["encoder_cache"].add(cache, reference_cache)
        else:
            errors[name].add(actual, expected)
        return expected

    edits = words = float_edits = float_word_edits = float_words = 0
    for name, features in clips.items():
        reference_tokens = decode(reference, features, initial_state, call=evaluate)
        tokens = decode(candidate, features, initial_state)
        reference_text, actual_text = tokenizer.decode(reference_tokens), tokenizer.decode(tokens)
        actual_edits, true_words = word_edits(transcript[name], actual_text)
        reference_edits, _ = word_edits(transcript[name], reference_text)
        changed_edits, changed_words = word_edits(reference_text, actual_text)
        edits += actual_edits
        words += true_words
        float_edits += reference_edits
        float_word_edits += changed_edits
        float_words += changed_words
        utterances[name] = {
            "chunks": len(features),
            "truth": transcript[name],
            "reference": reference_text,
            "candidate": actual_text,
            "token_match": reference_tokens == tokens,
        }
    return {
        "reference_words": words,
        "word_errors": edits,
        "reference_word_errors": float_edits,
        "word_error_rate": edits / words,
        "reference_word_error_rate": float_edits / words,
        "word_edits_vs_reference": float_word_edits,
        "word_error_rate_vs_reference": float_word_edits / float_words,
        "same_input_tensor_errors": {key: error.metrics() for key, error in errors.items()},
        "utterances": utterances,
    }


@torch.no_grad()
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assets", type=Path, default=MODEL_DIR / "downloads")
    parser.add_argument("--cache", type=Path, help="Evaluate a directory of three saved graphs against floating point")
    parser.add_argument("--continuous", type=int, metavar="REPETITIONS",
                        help="Decode repeated fixtures in one stream with short pauses")
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    if args.continuous is not None and args.continuous < 1:
        parser.error("--continuous requires a positive repetition count")
    torch.set_num_threads(4)
    torch._C._set_graph_executor_optimize(False)
    model = load_model(args.assets / "pretrained.pt")
    if args.continuous is None:
        samples = load_clips(args.assets, CALIBRATION + HOLDOUT)
        transcript = load_transcripts(args.assets)
    else:
        samples, transcript = load_continuous(args.assets, CALIBRATION + HOLDOUT, args.continuous)
    if args.cache:
        candidate, reference = cached_methods(args.cache), model
    else:
        candidate, reference = model, traced_methods(args.assets)
    tokenizer = sentencepiece.SentencePieceProcessor(model_file=str(args.assets / "bpe.model"))
    metrics = compare(candidate, reference, samples, transcript, tokenizer, model["encoder"].initial_state())
    report = json.dumps(metrics, indent=2) + "\n"
    if args.output:
        args.output.write_text(report, encoding="utf-8")
    print(report, end="")
    if not args.cache and any(not result["token_match"] for result in metrics["utterances"].values()):
        raise RuntimeError("Floating-point greedy token sequence differs from Icefall")


if __name__ == "__main__":
    main()
