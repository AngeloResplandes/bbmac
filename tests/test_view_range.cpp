// SPDX-FileCopyrightText: Copyright 2026 Mark Hall
// SPDX-License-Identifier: GPL-2.0-or-later
// VideoCore::ClampRangeToImage (texture_cache/view_range.h), the bound TextureCache::FindImage puts
// on a view that resolved to an image with fewer mips or layers (Supermedo/bloodborne_pc d259c2f):
// fixed cases, then every range up to 8x8 against every image up to 6x6 (the result stays inside
// the image, keeps at least one mip and layer, and an in-bounds range is left alone).
#include <cstdio>

#include "video_core/texture_cache/view_range.h"

namespace {
int failures = 0;
void Check(bool ok, const char* message) {
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", message);
    failures += !ok;
}

// The shape of VideoCore::SubresourceRange (types.h), without its slot_vector include chain.
struct Range {
    struct {
        u32 level = 0;
        u32 layer = 0;
    } base;
    struct {
        u32 levels = 1;
        u32 layers = 1;
    } extent;
};
// The u16 counts of newer shadPS4: the arithmetic must not wrap in 16 bits.
struct Range16 {
    struct {
        u16 level = 0;
        u16 layer = 0;
    } base;
    struct {
        u16 levels = 1;
        u16 layers = 1;
    } extent;
};

Range Make(u32 level, u32 levels, u32 layer, u32 layers) {
    Range r;
    r.base.level = level;
    r.extent.levels = levels;
    r.base.layer = layer;
    r.extent.layers = layers;
    return r;
}
bool Is(const Range& r, u32 level, u32 levels, u32 layer, u32 layers) {
    return r.base.level == level && r.extent.levels == levels && r.base.layer == layer &&
           r.extent.layers == layers;
}
} // namespace

int main() {
    using VideoCore::ClampRangeToImage;
    {
        Range r = Make(0, 4, 0, 1);
        Check(!ClampRangeToImage(r, 4, 1) && Is(r, 0, 4, 0, 1), "a range inside the image is unchanged");
    }
    {
        Range r = Make(0, 10, 0, 1);
        Check(ClampRangeToImage(r, 4, 1) && Is(r, 0, 4, 0, 1), "too many mips: cut to the image's");
    }
    {
        Range r = Make(5, 1, 0, 1);
        Check(ClampRangeToImage(r, 3, 1) && Is(r, 2, 1, 0, 1),
              "a constant mip index past the last mip: the last mip");
    }
    {
        Range r = Make(0, 1, 2, 6);
        Check(ClampRangeToImage(r, 1, 6) && Is(r, 0, 1, 2, 4), "layers past the end: cut");
    }
    {
        Range r = Make(0, 1, 7, 1);
        Check(ClampRangeToImage(r, 1, 1) && Is(r, 0, 1, 0, 1),
              "a slice of a single-layer image: layer 0");
    }
    {
        Range r = Make(0, 0, 0, 0);
        Check(!ClampRangeToImage(r, 2, 2) && Is(r, 0, 0, 0, 0),
              "an empty range inside the image is not touched");
    }
    {
        Range r = Make(1, 2, 0, 1);
        Check(ClampRangeToImage(r, 0, 0) && Is(r, 0, 1, 0, 1), "an image with 0 mips/layers counts as 1");
    }
    {
        Range16 r;
        r.base.level = 65535;
        r.extent.levels = 2;
        Check(ClampRangeToImage(r, 4, 1) && r.base.level == 3 && r.extent.levels == 1,
              "u16 counts: base + extent does not wrap");
    }

    long errors = 0;
    for (u32 levels = 0; levels <= 6; ++levels) {
        for (u32 layers = 0; layers <= 6; ++layers) {
            const u32 lv = levels ? levels : 1, ly = layers ? layers : 1;
            for (u32 b = 0; b <= 8; ++b) {
                for (u32 n = 1; n <= 8; ++n) {
                    for (u32 c = 0; c <= 8; ++c) {
                        for (u32 m = 1; m <= 8; ++m) {
                            Range r = Make(b, n, c, m);
                            const bool inside = b + n <= lv && c + m <= ly;
                            const bool clamped = ClampRangeToImage(r, levels, layers);
                            const bool bounded = r.base.level + r.extent.levels <= lv &&
                                                 r.base.layer + r.extent.layers <= ly &&
                                                 r.extent.levels >= 1 && r.extent.layers >= 1;
                            const bool kept = !inside || Is(r, b, n, c, m);
                            errors += clamped == inside || !bounded || !kept;
                        }
                    }
                }
            }
        }
    }
    std::printf("exhaustive ranges: %ld errors\n", errors);
    Check(errors == 0, "every clamped range stays inside its image, and only those outside move");
    std::printf("%s\n", failures ? "view range test FAILED" : "view range test passed");
    return failures ? 1 : 0;
}
