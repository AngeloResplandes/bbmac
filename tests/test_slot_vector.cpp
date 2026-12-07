// SPDX-FileCopyrightText: Copyright 2026 Mark Hall
// SPDX-License-Identifier: GPL-2.0-or-later
// Common::SlotVector (the texture cache's images and views) keeps every entry at a fixed address
// (Supermedo/bloodborne_pc 3a7cde8): a reference taken before insert() stays valid after the
// vector grows past several committed chunks. The grow-by-reallocation it replaced moved every
// entry, and TextureCache::FindDepthTarget read a freed image. Also: erase and reuse of slots,
// iteration over the stored entries only, and one destructor per live entry at the end.
#include <cstdio>
#include <vector>

#include "common/slot_vector.h"

namespace {
int failures = 0;
void Check(bool ok, const char* message) {
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", message);
    failures += !ok;
}

int live = 0;
// Large enough that 50000 of them span many 2 MiB chunks (about 12 MiB).
struct Entry {
    explicit Entry(u32 value_) : value{value_} {
        ++live;
    }
    Entry(Entry&& other) noexcept : value{other.value} {
        ++live;
    }
    Entry(const Entry&) = delete;
    Entry& operator=(const Entry&) = delete;
    ~Entry() {
        --live;
    }
    u32 value;
    u8 payload[252]{};
};
} // namespace

int main() {
    {
        Common::SlotVector<Entry> slots;
        constexpr u32 Count = 50000;
        std::vector<Common::SlotId> ids;
        std::vector<const Entry*> addresses;
        ids.reserve(Count);
        addresses.reserve(Count);

        const Common::SlotId first = slots.insert(0u);
        Entry& first_ref = slots[first];
        ids.push_back(first);
        addresses.push_back(&first_ref);
        for (u32 i = 1; i < Count; ++i) {
            const Common::SlotId id = slots.insert(i);
            ids.push_back(id);
            addresses.push_back(&slots[id]);
        }
        Check(&slots[first] == &first_ref && first_ref.value == 0,
              "a reference taken before 50000 inserts still names its entry");
        u32 moved = 0, wrong = 0;
        for (u32 i = 0; i < Count; ++i) {
            moved += &slots[ids[i]] != addresses[i];
            wrong += slots[ids[i]].value != i;
        }
        Check(moved == 0, "no entry moved as the vector grew");
        Check(wrong == 0, "every entry keeps its value");
        Check(slots.size() == Count && live == int(Count), "size and live entries match the inserts");

        // Erase every third entry, then insert again: freed slots are reused, nothing moves.
        u32 erased = 0;
        for (u32 i = 0; i < Count; i += 3) {
            slots.erase(ids[i]);
            ++erased;
        }
        Check(live == int(Count - erased) && slots.size() == Count - erased,
              "erase destroys the entry");
        u32 reused = 0;
        for (u32 i = 0; i < erased; ++i) {
            const Common::SlotId id = slots.insert(Count + i);
            reused += id.index < Count;
        }
        Check(reused == erased, "inserts after erase reuse the freed slots first");
        moved = 0;
        for (u32 i = 1; i < Count; i += 3) {
            moved += &slots[ids[i]] != addresses[i] || slots[ids[i]].value != i;
        }
        Check(moved == 0, "entries that were not erased stay where they were");

        std::size_t iterated = 0;
        for ([[maybe_unused]] const Entry& entry : slots) {
            ++iterated;
        }
        Check(iterated == slots.size() && iterated == Count, "iteration visits the stored entries only");
    }
    Check(live == 0, "destruction runs one destructor per live entry");
    std::printf("%s\n", failures ? "slot vector test FAILED" : "slot vector test passed");
    return failures ? 1 : 0;
}
