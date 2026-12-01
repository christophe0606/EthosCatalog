// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstddef>
#include <cstdint>

namespace span {
inline constexpr unsigned inputTileEdge = 21;
inline constexpr unsigned inputTileStride = 18;

struct TileGeometry {
    unsigned scale;
    unsigned inputEdge;

    constexpr bool valid() const {
        return (scale == 2 && (inputEdge == 160 || inputEdge == 320)) ||
               (scale == 3 && (inputEdge == 107 || inputEdge == 213));
    }
    constexpr unsigned paddedEdge() const { return 3 + ((inputEdge - 3 + 8) / 9) * 9; }
    constexpr unsigned outputEdge() const { return scale * inputEdge; }
    constexpr unsigned outputTileEdge() const { return scale * inputTileEdge; }
    constexpr unsigned tilesPerAxis() const { return 1 + (paddedEdge() - inputTileEdge) / inputTileStride; }
    constexpr size_t stripPixels() const { return outputTileEdge() * outputEdge(); }
};

// Input is interleaved byte RGB. The model takes one planar float32 tile.
bool sampleTile(TileGeometry geometry, const uint8_t *rgb, unsigned row, unsigned column, float *tile);

// Reuse an output-tile-height strip and commit rows as soon as all their
// contributing tiles have arrived. The tile order is row-major.
class TileStitcher {
public:
    struct Pixel {
        float rgb[3];
        float weight;
    };

    bool reset(TileGeometry geometry, Pixel *strip, size_t stripPixels, uint8_t *rgb, size_t rgbBytes);
    bool add(const float *tile);
    bool complete() const { return strip_ && rowsWritten_ == geometry_.outputEdge(); }

private:
    TileGeometry geometry_{};
    Pixel *strip_ = nullptr;
    uint8_t *rgb_ = nullptr;
    unsigned tilesRead_ = 0;
    unsigned rowsWritten_ = 0;
};
}
