// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "fbank.hpp"

#include <array>
#include <fstream>

int main(int argc, char **argv) {
    if (argc != 3) return 1;
    std::ifstream input(argv[1], std::ios::binary);
    std::ofstream output(argv[2], std::ios::binary);
    if (!input || !output) return 2;
    zipformer::Fbank bank;
    if (!bank.initialize()) return 3;

    // Change the caller's block size so the PCM and feature boundaries diverge.
    std::array<int16_t, 509> samples;
    for (unsigned block = 0; input; ++block) {
        const size_t step = 1 + block * 131 % samples.size();
        input.read(reinterpret_cast<char *>(samples.data()), step * sizeof(int16_t));
        const auto count = static_cast<size_t>(input.gcount()) / sizeof(int16_t);
        size_t consumed = 0;
        while (consumed < count) {
            consumed += bank.accept(samples.data() + consumed, count - consumed);
            if (!bank.ready()) continue;
            output.write(reinterpret_cast<const char *>(bank.features()),
                         zipformer::Fbank::chunkFrames * zipformer::Fbank::bands * sizeof(float));
            bank.release();
        }
    }
    return output ? 0 : 4;
}
