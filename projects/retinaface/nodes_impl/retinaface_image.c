// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "retinaface_image.h"

#include "NonMaximumSuppression.hpp"
#include <math.h>
#include <string.h>

void retinaface_camera_letterbox(const uint16_t *sensor, uint16_t *square)
{
    enum {
        SENSOR_WIDTH = 640,
        SENSOR_HEIGHT = 480,
        VIEW_WIDTH = SENSOR_HEIGHT / 2,
        PAD = (RETINAFACE_EDGE - VIEW_WIDTH) / 2,
    };
    for (unsigned y = 0; y < RETINAFACE_EDGE; ++y) {
        uint16_t *row = square + y * RETINAFACE_EDGE;
        memset(row, 0, PAD * sizeof(*row));
        // The camera mount puts the top of the scene at the left edge.
        // Rotate clockwise on the decimated grid while writing the upright row.
        const unsigned sensor_column = 2 * y;
        for (unsigned x = 0; x < VIEW_WIDTH; ++x) {
            const unsigned sensor_row = 2 * (VIEW_WIDTH - 1 - x);
            row[PAD + x] = sensor[sensor_row * SENSOR_WIDTH + sensor_column];
        }
        memset(row + PAD + VIEW_WIDTH, 0, PAD * sizeof(*row));
    }
}

void retinaface_rgb_input(const uint16_t *square, float *nhwc_rgb)
{
    for (unsigned i = 0; i < RETINAFACE_PIXELS; ++i) {
        const unsigned pixel = square[i];
        const unsigned red = pixel >> 11;
        const unsigned green = (pixel >> 5) & 63U;
        const unsigned blue = pixel & 31U;
        nhwc_rgb[3 * i] = (float)((red << 3) | (red >> 2));
        nhwc_rgb[3 * i + 1] = (float)((green << 2) | (green >> 4));
        nhwc_rgb[3 * i + 2] = (float)((blue << 3) | (blue >> 2));
    }
}

static float clip(float coordinate)
{
    return fminf(fmaxf(coordinate, 0.0f), RETINAFACE_EDGE - 1.0f);
}

uint32_t retinaface_decode(const RetinaFaceHead *heads, ScoredBox *workspace, ScoredBox *output)
{
    static const unsigned strides[RETINAFACE_HEAD_COUNT] = {32, 16, 8};
    static const float anchor_widths[RETINAFACE_HEAD_COUNT][2] = {{512, 256}, {128, 64}, {32, 16}};
    // The upstream 0.9 foreground threshold is equivalent to a logit gap of ln(9).
    const float threshold = 2.1972246f;
    uint32_t candidates = 0;
    for (unsigned level = 0; level < RETINAFACE_HEAD_COUNT; ++level) {
        const unsigned stride = strides[level];
        const unsigned cells = RETINAFACE_EDGE / stride;
        const RetinaFaceHead *head = heads + level;
        for (unsigned y = 0; y < cells; ++y) {
            for (unsigned x = 0; x < cells; ++x) {
                const unsigned cell = y * cells + x;
                const float *logits = head->logits + 4 * cell;
                for (unsigned anchor = 0; anchor < 2; ++anchor) {
                    const float gap = logits[2 + anchor] - logits[anchor];
                    if (gap < threshold) continue;
                    const float width = anchor_widths[level][anchor];
                    const float *deltas = head->deltas + 8 * cell + 4 * anchor;
                    const float cx = (float)(x * stride) + 7.5f + deltas[0] * width;
                    const float cy = (float)(y * stride) + 7.5f + deltas[1] * width;
                    const float hw = fmaxf(0.0f, 0.5f * (expf(deltas[2]) * width - 1.0f));
                    const float hh = fmaxf(0.0f, 0.5f * (expf(deltas[3]) * width - 1.0f));
                    // The shared NMS uses exclusive right and bottom edges.
                    // The +1 preserves upstream inclusive pixel widths and heights.
                    workspace[candidates++] = (ScoredBox){
                        clip(cx - hw), clip(cy - hh), clip(cx + hw) + 1.0f, clip(cy + hh) + 1.0f,
                        1.0f / (1.0f + expf(-gap)),
                    };
                }
            }
        }
    }
    uint32_t count = 0;
    const float nms_threshold = nextafterf(0.4f, 0.0f);
    scored_box_nms(workspace, candidates, nms_threshold, workspace, output,
                   RETINAFACE_MAX_BOXES, &count);
    return count;
}

static unsigned display_boundary(float model_coordinate, unsigned edge)
{
    const unsigned pixel = (unsigned)fminf(fmaxf(model_coordinate, 0.0f), RETINAFACE_EDGE);
    return (pixel * edge + RETINAFACE_EDGE - 1) / RETINAFACE_EDGE;
}

void retinaface_render(uint16_t *panel, const uint16_t *square, const ScoredBox *boxes,
                       uint32_t count, unsigned preview_edge)
{
    const unsigned left = (RETINAFACE_LCD_WIDTH - preview_edge) / 2;
    const unsigned top = (RETINAFACE_LCD_HEIGHT - preview_edge) / 2;
    const unsigned native_left = RETINAFACE_LCD_HEIGHT - top - preview_edge;
    unsigned source_rows[RETINAFACE_LCD_HEIGHT];
    for (unsigned j = 0; j < preview_edge; ++j) {
        source_rows[j] = ((preview_edge - 1 - j) * RETINAFACE_EDGE / preview_edge) * RETINAFACE_EDGE;
    }
    // Clockwise rotation of the landscape canvas. Render one contiguous native row at a time.
    for (unsigned x = 0; x < preview_edge; ++x) {
        const unsigned sx = x * RETINAFACE_EDGE / preview_edge;
        uint16_t *row = panel + (left + x) * RETINAFACE_LCD_HEIGHT + native_left;
        for (unsigned j = 0; j < preview_edge; ++j) {
            row[j] = square[source_rows[j] + sx];
        }
    }
    for (uint32_t i = 0; i < count; ++i) {
        const ScoredBox *box = boxes + i;
        const unsigned x0 = left + display_boundary(box->x0, preview_edge);
        const unsigned x1 = left + display_boundary(box->x1, preview_edge) - 1;
        const unsigned y0 = RETINAFACE_LCD_HEIGHT - top - display_boundary(box->y1, preview_edge);
        const unsigned y1 = RETINAFACE_LCD_HEIGHT - 1 - top - display_boundary(box->y0, preview_edge);
        for (unsigned x = x0; x <= x1; ++x) {
            panel[x * RETINAFACE_LCD_HEIGHT + y0] = 0xf800;
            panel[x * RETINAFACE_LCD_HEIGHT + y1] = 0xf800;
        }
        for (unsigned y = y0; y <= y1; ++y) {
            panel[x0 * RETINAFACE_LCD_HEIGHT + y] = 0xf800;
            panel[x1 * RETINAFACE_LCD_HEIGHT + y] = 0xf800;
        }
    }
}
