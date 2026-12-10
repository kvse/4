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
#include "bbport_gc_budget.h"

#ifndef MADV_PAGEOUT
#define MADV_PAGEOUT 21
#endif

namespace BbPageout {
inline std::atomic<std::uint64_t> bytes{0}; ///< paged out so far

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
    if (size < MinBytes || !Enabled() || !BbGcBudget::Short()) {
        return;
    }
    const std::uint64_t page = 4096;
    const std::uintptr_t first = (address + page - 1) & ~(page - 1);
    const std::uintptr_t last = (address + size) & ~(page - 1);
    if (last <= first) {
        return;
    }
    if (madvise(reinterpret_cast<void*>(first), last - first, MADV_PAGEOUT) == 0) {
        bytes.fetch_add(last - first, std::memory_order_relaxed);
    }
}
} // namespace BbPageout
