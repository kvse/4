// SPDX-License-Identifier: GPL-2.0-or-later
// ds3-native: after an upload, the game's own copy of the data goes to compressed swap (zram) while memory is short.
// On a PS4 the GPU reads the game's memory; here the GPU keeps a copy (vertex, texel and texture sources were ~400 MB
// of duplicates on an 8 GB phone, with zram 9 % used when Android stopped the game). MADV_PAGEOUT compresses the pages
// now; the game's next access decompresses them in place (a fault, fast with zram). BB_PAGEOUT=0: off.
#pragma once

#include <sys/mman.h>
#include <unistd.h>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <chrono>
#include "bbport_gc_budget.h"
#include "bbport_lazy_array.h"

#ifndef MADV_PAGEOUT
#define MADV_PAGEOUT 21
#endif

namespace BbPageout {
inline std::atomic<std::uint64_t> bytes{0}; ///< paged out so far
inline std::atomic<std::uint64_t> hot_skipped{0}; ///< bytes left in RAM: uploaded again soon after a page-out

/// Per 64 KiB block of the 40-bit space: the second (since start, +1) it last went to zram; 0 never. Data the game
/// rewrites every frame came straight back (2.2 GB sent to zram, ~250 MB of it staying out: stalls, 14 FPS): a block
/// uploaded again within 30 s of its page-out is hot and stays.
inline std::uint32_t* PagedAt(std::uint64_t block) {
    static LazyZeroArray<std::uint32_t>* table = [] {
        auto* t = new LazyZeroArray<std::uint32_t>();
        t->assign(std::size_t{1} << 24, 0);
        return t;
    }();
    return block < table->size() ? &(*table)[block] : nullptr;
}
inline std::uint32_t NowSeconds() {
    static const auto start = std::chrono::steady_clock::now();
    return static_cast<std::uint32_t>(
               std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - start).count()) + 1;
}

inline bool Enabled() {
    static const bool on = [] {
        const char* env = std::getenv("BB_PAGEOUT");
        return !(env && env[0] == '0');
    }();
    return on;
}

/// The whole pages (16 KiB and up) inside [address, address+size), if memory is short. Errors (a range in a shared granule's dma-buf
/// mapping, an old kernel) are ignored: the pages simply stay.
inline void AfterUpload(std::uintptr_t address, std::uint64_t size) {
    constexpr std::uint64_t MinBytes = 16 * 1024; // uploads come as runs of changed pages
    // ds3-native: always on small-RAM devices (BB_STAGING_LEAN): the save load peaked before memory counted as short.
    if (size < MinBytes || !Enabled() || !BbGcBudget::StagingShort()) {
        return;
    }
    const std::uint64_t page = 4096;
    const std::uintptr_t first = (address + page - 1) & ~(page - 1);
    const std::uintptr_t last = (address + size) & ~(page - 1);
    if (last <= first) {
        return;
    }
    const std::uint32_t now = NowSeconds();
    const std::uint64_t first_block = first >> 16, last_block = (last - 1) >> 16;
    for (std::uint64_t b = first_block; b <= last_block; ++b) {
        const std::uint32_t* at = PagedAt(b);
        if (at && *at != 0 && now - *at < 30) {
            hot_skipped.fetch_add(last - first, std::memory_order_relaxed);
            return;
        }
    }
    for (std::uint64_t b = first_block; b <= last_block; ++b) {
        if (std::uint32_t* at = PagedAt(b)) {
            *at = now; // racy between copy threads: a lost update only pages out once more
        }
    }
    if (madvise(reinterpret_cast<void*>(first), last - first, MADV_PAGEOUT) == 0) {
        bytes.fetch_add(last - first, std::memory_order_relaxed);
    }
}
} // namespace BbPageout
