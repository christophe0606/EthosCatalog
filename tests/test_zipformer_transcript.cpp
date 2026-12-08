// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "transcript.hpp"

#include <cassert>
#include <string>
#include <type_traits>
#include <vector>

using zipformer::Transcript;
static_assert(std::is_trivially_copyable_v<Transcript>);

int main() {
    Transcript wrapping;
    const std::string prefix(Transcript::columns - 4, 'A');
    assert(wrapping.append(prefix));
    assert(!wrapping.append(" \t"));
    assert(wrapping.append("ICE"));
    assert(wrapping.line(0) == prefix + " ICE");
    assert(wrapping.append("FALL"));
    assert(wrapping.lineCount() == 2);
    assert(wrapping.line(0) == prefix);
    assert(wrapping.line(1) == "ICEFALL");

    Transcript full;
    const std::string exact(Transcript::columns, 'B');
    full.append(exact + " NEXT");
    assert(full.line(0) == exact);
    assert(full.line(1) == "NEXT");

    Transcript longWord;
    longWord.append(exact + "CC");
    assert(longWord.line(0) == exact);
    assert(longWord.line(1) == "CC");

    Transcript scrolling;
    for (unsigned row = 0; row < Transcript::rows + 3; ++row) {
        if (row != 0) scrolling.append("\n");
        scrolling.append(std::to_string(row));
    }
    assert(scrolling.lineCount() == Transcript::rows);
    assert(scrolling.scrollCount() == 3);
    for (unsigned row = 0; row < Transcript::rows; ++row) {
        assert(scrolling.line(row) == std::to_string(row + 3));
    }

    Transcript continuous;
    for (unsigned row = 0; row < Transcript::rows + 3; ++row) {
        continuous.append(" ");
        continuous.append(std::string(Transcript::columns, static_cast<char>('A' + row)));
    }
    assert(continuous.lineCount() == Transcript::rows);
    assert(continuous.scrollCount() == 3);
    for (unsigned row = 0; row < Transcript::rows; ++row) {
        assert(continuous.line(row) ==
               std::string(Transcript::columns, static_cast<char>('D' + row)));
    }

    constexpr unsigned pixels = Transcript::width * Transcript::height;
    std::vector<uint16_t> frame(pixels + 2, 0x1234);
    Transcript drawing;
    drawing.append("A");
    drawing.render(frame.data() + 1);
    const auto pixel = [&](unsigned x, unsigned y) {
        return frame[1 + x * Transcript::height + Transcript::height - 1 - y];
    };
    assert(frame.front() == 0x1234 && frame.back() == 0x1234);
    assert(pixel(Transcript::margin, Transcript::margin) == 0);
    assert(pixel(Transcript::margin, Transcript::margin + Transcript::scale) == 0xffff);
    assert(pixel(0, 0) == 0);
}
