// SPDX-FileCopyrightText: Copyright 2026 Mark Hall
// SPDX-License-Identifier: GPL-2.0-or-later
// The build mark beside a cache file (video_core/cache_build_tag.h): the Metal pipeline archive is
// only loaded when it names the build that is loading it. A cache written by another build, one
// from before the mark (no file) and one with another layout are all rejected, never read.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <unistd.h>
#include <string>

#include "video_core/cache_build_tag.h"

namespace fs = std::filesystem;
using CacheBuildTag::Check;

static int failures = 0;
#define EXPECT(cond)                                                                               \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::printf("FAIL line %d: %s\n", __LINE__, #cond);                                    \
            ++failures;                                                                            \
        }                                                                                          \
    } while (0)

static void WriteRaw(const fs::path& file, const std::string& text) {
    std::ofstream{file, std::ios::binary | std::ios::trunc} << text;
}

int main() {
    const fs::path dir = fs::temp_directory_path() / ("bb_cache_build_tag_" + std::to_string(getpid()));
    fs::create_directories(dir);
    const fs::path archive = dir / "pipelines.binaryarchive";
    WriteRaw(archive, "metal archive bytes");

    // No mark: written before the mark existed.
    EXPECT(CacheBuildTag::Verify(archive, "aaaaaaaaaaaaaaaa") == Check::Missing);

    // Same build: accepted.
    EXPECT(CacheBuildTag::Write(archive, "aaaaaaaaaaaaaaaa"));
    std::string found;
    EXPECT(CacheBuildTag::Verify(archive, "aaaaaaaaaaaaaaaa", &found) == Check::Match);
    EXPECT(found == "aaaaaaaaaaaaaaaa");

    // Another build: rejected, and it names the one that wrote it.
    EXPECT(CacheBuildTag::Verify(archive, "bbbbbbbbbbbbbbbb", &found) == Check::Mismatch);
    EXPECT(found == "aaaaaaaaaaaaaaaa");

    // Rewritten by the other build: accepted by that one only.
    EXPECT(CacheBuildTag::Write(archive, "bbbbbbbbbbbbbbbb"));
    EXPECT(CacheBuildTag::Verify(archive, "bbbbbbbbbbbbbbbb") == Check::Match);
    EXPECT(CacheBuildTag::Verify(archive, "aaaaaaaaaaaaaaaa") == Check::Mismatch);
    EXPECT(!fs::exists(CacheBuildTag::TagPath(archive).string() + ".tmp"));

    // Other layouts: a bare build string (the old layout, no magic), an empty file, a truncated
    // file, extra lines, another layout version. None is a match, none crashes.
    const fs::path tag = CacheBuildTag::TagPath(archive);
    for (const char* content : {"bbbbbbbbbbbbbbbb\n", "", "bbport cache build 1", "bbport cache build 1\n",
                                "bbport cache build 1\nbbbbbbbbbbbbbbbb\nextra\n",
                                "bbport cache build 2\nbbbbbbbbbbbbbbbb\n", "\xff\xfe\x00garbage"}) {
        WriteRaw(tag, content);
        EXPECT(CacheBuildTag::Verify(archive, "bbbbbbbbbbbbbbbb") == Check::Mismatch);
    }
    // The empty build never matches an empty tag.
    EXPECT(CacheBuildTag::Verify(archive, "") == Check::Mismatch);

    // No tag present (an archive from before the mark): not a match, and the constructor's answer
    // to anything but a match is Discard, which leaves neither file.
    fs::remove(tag);
    WriteRaw(archive, "metal archive bytes");
    EXPECT(CacheBuildTag::Verify(archive, "bbbbbbbbbbbbbbbb") == Check::Missing);
    CacheBuildTag::Discard(archive);
    EXPECT(!fs::exists(archive) && !fs::exists(tag));
    WriteRaw(archive, "metal archive bytes");
    EXPECT(CacheBuildTag::Write(archive, "bbbbbbbbbbbbbbbb"));

    // Discard removes both.
    CacheBuildTag::Discard(archive);
    EXPECT(!fs::exists(archive) && !fs::exists(tag));
    EXPECT(CacheBuildTag::Verify(archive, "bbbbbbbbbbbbbbbb") == Check::Missing);

    fs::remove_all(dir);
    std::printf(failures ? "FAIL: cache-build-tag-test (%d)\n" : "PASS: cache-build-tag-test\n",
                failures);
    return failures ? 1 : 0;
}
