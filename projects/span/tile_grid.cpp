// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "tile_grid.hpp"

#include <algorithm>
#include <cmath>

namespace span {
namespace {
unsigned reflect(unsigned index, unsigned edge) {
    return index < edge ? index : 2 * edge - 2 - index;
}

float taper(unsigned local, unsigned tileIndex, unsigned count, unsigned tileEdge, unsigned overlap) {
    const bool leading = tileIndex && local < overlap;
    const bool trailing = tileIndex + 1 < count && local >= tileEdge - overlap;
    if (!leading && !trailing) return 1.0f;
    const unsigned fromEdge = leading ? local : tileEdge - 1 - local;
    const float start = 1.0f / (overlap + 1);
    return start + (1.0f - start) * fromEdge / (overlap - 1);
}
}

bool sampleTile(TileGeometry geometry, const uint8_t *rgb, unsigned row, unsigned column, float *tile) {
    if (!geometry.valid() || !rgb || !tile ||
        row >= geometry.tilesPerAxis() || column >= geometry.tilesPerAxis()) {
        return false;
    }
    constexpr size_t plane = inputTileEdge * inputTileEdge;
    for (unsigned y = 0; y < inputTileEdge; ++y) {
        const unsigned sourceY = reflect(inputTileStride * row + y, geometry.inputEdge);
        for (unsigned x = 0; x < inputTileEdge; ++x) {
            const unsigned sourceX = reflect(inputTileStride * column + x, geometry.inputEdge);
            const uint8_t *pixel = rgb + 3 * (sourceY * geometry.inputEdge + sourceX);
            const unsigned position = y * inputTileEdge + x;
            for (unsigned channel = 0; channel < 3; ++channel) {
                tile[channel * plane + position] = static_cast<float>(pixel[channel]) / 255.0f;
            }
        }
    }
    return true;
}

bool TileStitcher::reset(TileGeometry geometry, Pixel *strip, size_t stripPixels,
                         uint8_t *rgb, size_t rgbBytes) {
    strip_ = nullptr;
    if (!geometry.valid() || !strip || !rgb || stripPixels < geometry.stripPixels() ||
        rgbBytes < 3 * geometry.outputEdge() * geometry.outputEdge()) {
        return false;
    }
    geometry_ = geometry;
    rgb_ = rgb;
    tilesRead_ = 0;
    rowsWritten_ = 0;
    std::fill_n(strip, geometry.stripPixels(), Pixel{});
    strip_ = strip;
    return true;
}

bool TileStitcher::add(const float *tile) {
    if (!strip_ || !tile || complete()) return false;
    const unsigned count = geometry_.tilesPerAxis();
    const unsigned row = tilesRead_ / count;
    const unsigned column = tilesRead_ % count;
    const unsigned edge = geometry_.outputEdge();
    const unsigned tileEdge = geometry_.outputTileEdge();
    const unsigned stride = geometry_.scale * inputTileStride;
    const unsigned overlap = tileEdge - stride;
    const unsigned startY = row * stride;
    const unsigned startX = column * stride;
    const size_t plane = tileEdge * tileEdge;
    for (unsigned y = 0; y < tileEdge && startY + y < edge; ++y) {
        Pixel *line = strip_ + ((startY + y) % tileEdge) * edge;
        const float weightY = taper(y, row, count, tileEdge, overlap);
        for (unsigned x = 0; x < tileEdge && startX + x < edge; ++x) {
            Pixel &target = line[startX + x];
            const float weight = weightY * taper(x, column, count, tileEdge, overlap);
            for (unsigned channel = 0; channel < 3; ++channel) {
                target.rgb[channel] += tile[channel * plane + y * tileEdge + x] * weight;
            }
            target.weight += weight;
        }
    }

    ++tilesRead_;
    if (column + 1 != count) return true;
    const unsigned ready = row + 1 == count ? edge : std::min(edge, startY + stride);
    for (; rowsWritten_ < ready; ++rowsWritten_) {
        Pixel *line = strip_ + (rowsWritten_ % tileEdge) * edge;
        uint8_t *destination = rgb_ + 3 * rowsWritten_ * edge;
        for (unsigned x = 0; x < edge; ++x) {
            Pixel &pixel = line[x];
            for (unsigned channel = 0; channel < 3; ++channel) {
                const float value = pixel.rgb[channel] / pixel.weight;
                if (!std::isfinite(value)) {
                    strip_ = nullptr;
                    return false;
                }
                destination[3 * x + channel] = static_cast<uint8_t>(
                    std::nearbyint(255.0f * std::clamp(value, 0.0f, 1.0f)));
            }
            pixel = {};
        }
    }
    return true;
}
}
