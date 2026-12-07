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
    // Formats Metal has no texture format for get a same-size unsigned integer one.
    CHECK(PixelFormat(F::eR8Uscaled) == 0);
    CHECK(SameSizePixelFormat(F::eR8Uscaled) == MTLPixelFormatR8Uint);
    CHECK(SameSizePixelFormat(F::eR8G8Sscaled) == MTLPixelFormatRG8Uint);
    CHECK(SameSizePixelFormat(F::eR16Uscaled) == MTLPixelFormatR16Uint);
    CHECK(SameSizePixelFormat(F::eR16G16Sscaled) == MTLPixelFormatRG16Uint);
    CHECK(SameSizePixelFormat(F::eR8G8B8A8Uscaled) == MTLPixelFormatRGBA8Uint);
    CHECK(SameSizePixelFormat(F::eA2B10G10R10SnormPack32) == MTLPixelFormatR32Uint);
    CHECK(SameSizePixelFormat(F::eR16G16B16A16Uscaled) == MTLPixelFormatRGBA16Uint);
    // No same-size Metal format: 3-channel and block compressed without a Metal twin.
    CHECK(SameSizePixelFormat(F::eR8G8B8Unorm) == 0);
    CHECK(SameSizePixelFormat(F::eR32G32B32Sfloat) == 0);
    CHECK(SameSizePixelFormat(F::eR16G16B16Unorm) == 0);
    CHECK(SameSizePixelFormat(F::eUndefined) == 0);
    CHECK(SameSizePixelFormat(F::eAstc4x4UnormBlock) == 0);
    if (failures == 0) {
        std::printf("vk_to_mtl fallback test: OK\n");
    }
    return failures == 0 ? 0 : 1;
}
