// SPDX-License-Identifier: GPL-2.0-or-later
// bbport: address-space reservation for Common::SlotVector (gpu/shadps4/common/slot_vector.h),
// after upstream shadPS4's src/common/slot_vector.cpp. Reserved pages cost no memory until
// committed, so a SlotVector can keep every entry at a fixed address.

#include <cstddef>
#include <sys/mman.h>

#include "common/assert.h"
#include "common/slot_vector.h"

namespace Common {

void* SlotVectorReservePages(std::size_t size) noexcept {
    void* const base = mmap(nullptr, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    ASSERT_MSG(base != MAP_FAILED, "SlotVector: reserving address space failed");
    return base;
}

void SlotVectorCommitPages(void* address, std::size_t size) noexcept {
    void* const result =
        mmap(address, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    ASSERT_MSG(result == address, "SlotVector: committing memory failed");
}

void SlotVectorReleasePages(void* base, std::size_t size) noexcept {
    if (!base) {
        return;
    }
    munmap(base, size);
}

} // namespace Common
