// SPDX-FileCopyrightText: Copyright 2026 Mark Hall
// SPDX-License-Identifier: GPL-2.0-or-later
// bbport: the arithmetic of TextureCache's ClampViewRange (Supermedo/bloodborne_pc d259c2f), on its
// own so tests/test_view_range.cpp can check it without a texture cache.

#pragma once

#include <algorithm>
#include "common/types.h"

namespace VideoCore {

/// Clamps a view's subresource range (any type with base.level/layer and extent.levels/layers)
/// to an image with `image_levels` mips and `image_layers` layers (0 counts as 1). The range
/// keeps at least one mip and one layer. Returns whether it reached past the image.
template <typename Range>
bool ClampRangeToImage(Range& range, u32 image_levels, u32 image_layers) {
    // In u32 throughout: the counts are u16 in newer shadPS4 (u32 here).
    const u32 levels = std::max<u32>(image_levels, 1u);
    const u32 layers = std::max<u32>(image_layers, 1u);
    if (u32(range.base.level) + range.extent.levels <= levels &&
        u32(range.base.layer) + range.extent.layers <= layers) {
        return false;
    }
    const u32 level = std::min<u32>(range.base.level, levels - 1);
    const u32 layer = std::min<u32>(range.base.layer, layers - 1);
    range.base.level = static_cast<decltype(range.base.level)>(level);
    range.base.layer = static_cast<decltype(range.base.layer)>(layer);
    range.extent.levels = static_cast<decltype(range.extent.levels)>(
        std::clamp<u32>(range.extent.levels, 1u, levels - level));
    range.extent.layers = static_cast<decltype(range.extent.layers)>(
        std::clamp<u32>(range.extent.layers, 1u, layers - layer));
    return true;
}

} // namespace VideoCore
