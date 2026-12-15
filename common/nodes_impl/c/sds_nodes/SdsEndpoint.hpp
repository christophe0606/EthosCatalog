// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "SdsTiming.hpp"
#include <cstddef>
#include <type_traits>

namespace sds_node_detail {

/** @brief Defer managed constructors' hardware requirements in direct-only
 * projects. */
template <class Settings, class Expected>
using EnableSettings =
    std::enable_if_t<std::is_same_v<Settings, Expected>, int>;

template <typename Sample, int samples> constexpr int32_t recordBytes() {
  static_assert(std::is_trivially_copyable_v<Sample>,
                "SDS records contain raw sample bytes");
  static_assert(samples > 0 && samples <= INT32_MAX / sizeof(Sample),
                "SDS record size must fit in a positive int32_t");
  return static_cast<int32_t>(samples * sizeof(Sample));
}

} // namespace sds_node_detail
