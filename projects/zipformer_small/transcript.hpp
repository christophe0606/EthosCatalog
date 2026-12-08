// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace zipformer {

class Transcript {
public:
    static constexpr unsigned width = 800;
    static constexpr unsigned height = 480;
    static constexpr unsigned margin = 16;
    static constexpr unsigned scale = 3;
    static constexpr unsigned cellWidth = 6 * scale;
    static constexpr unsigned lineHeight = 26;
    static constexpr unsigned columns = (width - 2 * margin) / cellWidth;
    static constexpr unsigned rows = (height - 2 * margin) / lineHeight;

    // Accept incremental detokenized English text, including partial words.
    bool append(std::string_view text);

    unsigned lineCount() const { return count_; }
    uint32_t scrollCount() const { return scrolls_; }
    std::string_view line(unsigned index) const;
    void render(uint16_t *frame) const;

private:
    using Line = std::array<char, columns + 1>;

    Line &currentLine() { return lines_[(first_ + count_ - 1) % rows]; }
    void nextLine();
    void appendCharacter(char c);

    std::array<Line, rows> lines_{};
    unsigned first_ = 0;
    unsigned count_ = 1;
    unsigned length_ = 0;
    unsigned wordStart_ = 0;
    uint32_t scrolls_ = 0;
    bool pendingSpace_ = false;
};

}  // namespace zipformer
