// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "nodes_impl/c/NodeSupport.hpp"

template <typename Sample, int block>
class Capture : public GenericSource<Sample, block> {
public:
    Capture(FIFOBase<Sample> &output, const CaptureParams &params)
        : GenericSource<Sample, block>(output), microphone_(params.hw_->microphone) {
        static_assert(block == MIC_BLOCK_SAMPLES);
    }

    cg_status init() final { return microphone_ ? CG_SUCCESS : CG_INIT_FAILURE; }

    int run() final {
        bool gap = false;
        const int status = microphone_->read(this->getWriteBuffer(), gap);
        if (status) return status;
        if (gap) ++zipformer_demo_stats.capture_gaps;
        return CG_SUCCESS;
    }

private:
    ZipformerMicrophone *microphone_;
};
