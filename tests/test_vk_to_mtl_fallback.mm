// SPDX-FileCopyrightText: Copyright 2026 Mark Hall
// SPDX-License-Identifier: GPL-2.0-or-later
// VkToMtl::SameSizePixelFormat: the Metal side of 5a09b8f (an unknown format falls back to a
// same-size one). Pure mapping, no device needed.

#import <Metal/Metal.h>

#include <cstdio>

#include "video_core/renderer_metal/vk_to_mtl.h"

using Metal::VkToMtl::PixelFormat;
using Metal::VkToMtl::SameSizePixelFormat;

static int failures = 0;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                            \
            ++failures;                                                                            \
        }                                                                                          \
    } while (0)

int main() {
    using F = vk::Format;
    // A format Metal has keeps its own mapping.
    CHECK(SameSizePixelFormat(F::eR8G8B8A8Unorm) == PixelFormat(F::eR8G8B8A8Unorm));
    CHECK(SameSizePixelFormat(F::eBc7UnormBlock) == PixelFormat(F::eBc7UnormBlock));
    CHECK(SameSizePixelFormat(F::eD32Sfloat) == PixelFormat(F::eD32Sfloat));
    // The packed formats SurfaceFormat returns without a Metal twin.
    CHECK(PixelFormat(F::eA2B10G10R10SnormPack32) == 0);
    CHECK(SameSizePixelFormat(F::eA2B10G10R10SnormPack32) == MTLPixelFormatRGB10A2Unorm);
    CHECK(PixelFormat(F::eA2B10G10R10SintPack32) == 0);
    CHECK(SameSizePixelFormat(F::eA2B10G10R10SintPack32) == MTLPixelFormatR32Sint);
    // 3-channel 32 bit: no Metal format, the same answer as before the fallback existed.
    CHECK(SameSizePixelFormat(F::eR32G32B32Sfloat) == 0);
    CHECK(SameSizePixelFormat(F::eR32G32B32Uint) == 0);
    CHECK(SameSizePixelFormat(F::eR32G32B32Sint) == 0);
    // Numeric class is kept for the formats beyond the table (scaled/packed one-offs).
    CHECK(SameSizePixelFormat(F::eR8Uscaled) == MTLPixelFormatR8Unorm);
    CHECK(SameSizePixelFormat(F::eR16G16Sscaled) == MTLPixelFormatRG16Unorm);
    CHECK(SameSizePixelFormat(F::eR8G8B8A8Uscaled) == MTLPixelFormatRGBA8Unorm);
    CHECK(SameSizePixelFormat(F::eR16Sscaled) == MTLPixelFormatR16Unorm);
    CHECK(SameSizePixelFormat(F::eR8G8B8A8Sint) == PixelFormat(F::eR8G8B8A8Sint));
    CHECK(SameSizePixelFormat(F::eUndefined) == 0);
    CHECK(SameSizePixelFormat(F::eAstc4x4UnormBlock) == 0);
    // The attachment rule: only non-integer stand-ins.
    CHECK(Metal::VkToMtl::IsFloatClassPixelFormat(MTLPixelFormatRGB10A2Unorm));
    CHECK(!Metal::VkToMtl::IsFloatClassPixelFormat(MTLPixelFormatR32Sint));
    CHECK(!Metal::VkToMtl::IsFloatClassPixelFormat(0));
    if (failures == 0) {
        std::printf("vk_to_mtl fallback test: OK\n");
    }
    return failures == 0 ? 0 : 1;
}
