// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "transcript.hpp"

#include <algorithm>

namespace zipformer {
namespace {

// Columns of the 5x7 glyphs, starting at the top pixel in bit zero.
constexpr uint8_t letters[26][5] = {
    {0x7e, 0x11, 0x11, 0x11, 0x7e}, {0x7f, 0x49, 0x49, 0x49, 0x36}, {0x3e, 0x41, 0x41, 0x41, 0x22},
    {0x7f, 0x41, 0x41, 0x22, 0x1c}, {0x7f, 0x49, 0x49, 0x49, 0x41}, {0x7f, 0x09, 0x09, 0x09, 0x01},
    {0x3e, 0x41, 0x49, 0x49, 0x7a}, {0x7f, 0x08, 0x08, 0x08, 0x7f}, {0x00, 0x41, 0x7f, 0x41, 0x00},
    {0x20, 0x40, 0x41, 0x3f, 0x01}, {0x7f, 0x08, 0x14, 0x22, 0x41}, {0x7f, 0x40, 0x40, 0x40, 0x40},
    {0x7f, 0x02, 0x0c, 0x02, 0x7f}, {0x7f, 0x04, 0x08, 0x10, 0x7f}, {0x3e, 0x41, 0x41, 0x41, 0x3e},
    {0x7f, 0x09, 0x09, 0x09, 0x06}, {0x3e, 0x41, 0x51, 0x21, 0x5e}, {0x7f, 0x09, 0x19, 0x29, 0x46},
    {0x46, 0x49, 0x49, 0x49, 0x31}, {0x01, 0x01, 0x7f, 0x01, 0x01}, {0x3f, 0x40, 0x40, 0x40, 0x3f},
    {0x1f, 0x20, 0x40, 0x20, 0x1f}, {0x3f, 0x40, 0x38, 0x40, 0x3f}, {0x63, 0x14, 0x08, 0x14, 0x63},
    {0x07, 0x08, 0x70, 0x08, 0x07}, {0x61, 0x51, 0x49, 0x45, 0x43},
};
constexpr uint8_t digits[10][5] = {
    {62, 81, 73, 69, 62}, {0, 66, 127, 64, 0}, {66, 97, 81, 73, 70}, {33, 65, 69, 75, 49},
    {24, 20, 18, 127, 16}, {39, 69, 69, 69, 57}, {60, 74, 73, 73, 48}, {1, 113, 9, 5, 3},
    {54, 73, 73, 73, 54}, {6, 73, 73, 41, 30},
};
constexpr uint8_t space[5] = {};
constexpr uint8_t apostrophe[5] = {0, 0, 0x03, 0, 0};
constexpr uint8_t hyphen[5] = {0, 0x08, 0x08, 0x08, 0};
constexpr uint8_t period[5] = {0, 0x60, 0x60, 0, 0};
constexpr uint8_t question[5] = {0x02, 0x01, 0x59, 0x09, 0x06};

const uint8_t *glyphFor(char c) {
    if (c >= 'a' && c <= 'z') return letters[c - 'a'];
    if (c >= 'A' && c <= 'Z') return letters[c - 'A'];
    if (c >= '0' && c <= '9') return digits[c - '0'];
    switch (c) {
        case ' ': return space;
        case '\'': return apostrophe;
        case '-': return hyphen;
        case '.': return period;
        default: return question;
    }
}

}  // namespace

std::string_view Transcript::line(unsigned index) const {
    return index < count_ ? std::string_view(lines_[(first_ + index) % rows].data())
                          : std::string_view();
}

void Transcript::nextLine() {
    if (count_ < rows) {
        ++count_;
    } else {
        first_ = (first_ + 1) % rows;
        ++scrolls_;
    }
    currentLine()[0] = '\0';
    length_ = 0;
    wordStart_ = 0;
    pendingSpace_ = false;
}

void Transcript::appendCharacter(char c) {
    if (pendingSpace_) {
        if (length_ + 1 >= columns) {
            nextLine();
        } else {
            currentLine()[length_++] = ' ';
            wordStart_ = length_;
        }
        pendingSpace_ = false;
    }
    if (length_ == columns) {
        // Move the whole trailing word when the next piece overflows the row.
        // A word wider than the viewport is split at the column boundary.
        auto &previous = currentLine();
        const unsigned start = wordStart_;
        nextLine();
        if (start != 0) {
            length_ = columns - start;
            std::copy_n(previous.data() + start, length_, currentLine().data());
            previous[start - 1] = '\0';
        }
    }
    auto &current = currentLine();
    current[length_++] = c;
    current[length_] = '\0';
}

bool Transcript::append(std::string_view text) {
    bool changed = false;
    for (char c : text) {
        if (c == ' ' || c == '\t' || c == '\r') {
            pendingSpace_ = length_ != 0;
        } else if (c == '\n') {
            nextLine();
            changed = true;
        } else if (c >= '!' && c <= '~') {
            appendCharacter(c);
            changed = true;
        }
    }
    return changed;
}

void Transcript::render(uint16_t *frame) const {
    std::fill_n(frame, width * height, uint16_t{0});
    for (unsigned row = 0; row < count_; ++row) {
        const unsigned top = margin + row * lineHeight;
        unsigned left = margin;
        for (char c : line(row)) {
            const uint8_t *glyph = glyphFor(c);
            for (unsigned x = 0; x < 5; ++x) {
                for (unsigned y = 0; y < 7; ++y) {
                    if ((glyph[x] & (1U << y)) == 0) continue;
                    for (unsigned dx = 0; dx < scale; ++dx) {
                        // The panel stores one landscape column from bottom to top.
                        const unsigned base = (left + x * scale + dx) * height;
                        const unsigned bottom = height - top - (y + 1) * scale;
                        std::fill_n(frame + base + bottom, scale, uint16_t{0xffff});
                    }
                }
            }
            left += cellWidth;
        }
    }
}

}  // namespace zipformer
