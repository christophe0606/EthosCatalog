// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#include "program_loader.hpp"

#include <executorch/extension/data_loader/buffer_data_loader.h>
#include <executorch/schema/extended_header.h>

#include <cstring>

namespace span {
namespace {
using namespace executorch::runtime;

alignas(32) uint8_t program[704 * 1024] __attribute__((section(".bss.span_program")));

class ProgramLoader final : public DataLoader {
public:
    ProgramLoader(const uint8_t *model, size_t model_size, size_t program_size)
        : model_(model, model_size), program_(program, program_size) {}

    Result<FreeableBuffer> load(size_t offset, size_t bytes,
                                const SegmentInfo &info) const override {
        return loader(info).load(offset, bytes, info);
    }

    Error load_into(size_t offset, size_t bytes,
                    const SegmentInfo &info, void *out) const override {
        return loader(info).load_into(offset, bytes, info, out);
    }

    Result<size_t> size() const override { return model_.size(); }

private:
    const executorch::extension::BufferDataLoader &loader(const SegmentInfo &info) const {
        return info.segment_type == SegmentInfo::Type::Program ? program_ : model_;
    }

    const executorch::extension::BufferDataLoader model_;
    const executorch::extension::BufferDataLoader program_;
};
}

std::unique_ptr<executorch::runtime::DataLoader> make_program_loader(
    const uint8_t *model, size_t model_size, size_t &program_size) {
    program_size = 0;
    if (!model || model_size < ExtendedHeader::kNumHeadBytes) return {};
    const auto header = ExtendedHeader::Parse(model, ExtendedHeader::kNumHeadBytes);
    if (!header.ok() || header->program_size < ExtendedHeader::kNumHeadBytes ||
        header->program_size > sizeof(program) ||
        header->segment_base_offset >= model_size ||
        header->program_size > header->segment_base_offset) {
        return {};
    }
    program_size = static_cast<size_t>(header->program_size);
    std::memcpy(program, model, program_size);
    return std::make_unique<ProgramLoader>(model, model_size, program_size);
}
}
