// SPDX-FileCopyrightText: Copyright 2026 Mark Hall
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

// bbport: the shader build (gpu/CMakeLists.txt, BB_SHADER_BUILD) that wrote a cache file whose
// own format has no room for it: the Metal pipeline archive is Apple's, written by Metal. The
// build sits in a small file beside it. A cache is only loaded when this file names the build
// that is loading it; a cache without one (written before the mark existed) or with a layout this
// code does not know counts as another build's.
namespace CacheBuildTag {

/// The first line: names the layout, so a later change of it reads as a mismatch, never as a build.
inline constexpr std::string_view kMagic = "bbport cache build 1";

enum class Check {
    Match,
    Missing,  ///< no tag file (a cache written before the mark)
    Mismatch, ///< another build's tag, or one in a layout this code does not know
};

inline std::filesystem::path TagPath(const std::filesystem::path& cache) {
    return std::filesystem::path{cache.string() + ".build"};
}

/// The build `tag_file` names; empty when the file is absent or in another layout.
inline std::string Read(const std::filesystem::path& tag_file) {
    std::ifstream in{tag_file, std::ios::binary};
    if (!in) {
        return {};
    }
    std::string magic, build, extra;
    if (!std::getline(in, magic) || magic != kMagic || !std::getline(in, build) ||
        std::getline(in, extra) || build.empty()) {
        return {};
    }
    return build;
}

/// Compares the tag beside `cache` with `build`; `found` (if given) gets what the file names.
inline Check Verify(const std::filesystem::path& cache, std::string_view build,
                    std::string* found = nullptr) {
    std::error_code ec;
    const auto tag_file = TagPath(cache);
    if (!std::filesystem::exists(tag_file, ec)) {
        return Check::Missing;
    }
    std::string written = Read(tag_file);
    const bool same = !written.empty() && written == build;
    if (found) {
        *found = std::move(written);
    }
    return same ? Check::Match : Check::Mismatch;
}

/// Writes the tag beside `cache` (a temporary file renamed over it); false on failure.
inline bool Write(const std::filesystem::path& cache, std::string_view build) {
    const auto tag_file = TagPath(cache);
    const std::filesystem::path temp{tag_file.string() + ".tmp"};
    {
        std::ofstream out{temp, std::ios::binary | std::ios::trunc};
        out << kMagic << '\n' << build << '\n';
        if (!out.flush()) {
            return false;
        }
    }
    std::error_code ec;
    std::filesystem::rename(temp, tag_file, ec);
    if (ec) {
        std::filesystem::remove(temp, ec);
        return false;
    }
    return true;
}

/// Removes the cache and its tag.
inline void Discard(const std::filesystem::path& cache) {
    std::error_code ec;
    std::filesystem::remove(cache, ec);
    std::filesystem::remove(TagPath(cache), ec);
}

} // namespace CacheBuildTag
