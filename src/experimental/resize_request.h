// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include <cstdint>
#include <string>
#include <vector>
namespace wnn {
struct PrefixSegment { uint32_t reading_length; std::wstring text; };
struct ResizeRequest {
    uint32_t target_length = 0;
    std::vector<PrefixSegment> prefix;
};
}
