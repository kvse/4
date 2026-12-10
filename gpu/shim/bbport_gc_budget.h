// SPDX-License-Identifier: GPL-2.0-or-later
// bbport: the texture collector's memory budget, live (BB_GC_BUDGET_MB is its start). On a phone the
// GPU's memory is the system's RAM, shared with the game's direct memory and with Android: when the
// system runs short (MemAvailable low, zram swap filling) the budget steps down, and the collector
// frees idle textures sooner; it steps back up, slowly, when memory recovers (never above the
// start). BB_GC_ADAPT=0 keeps the start value.
//
// The budget is an atomic read by whichever thread runs the collector (GarbageCollectImages) and
// written by the watcher thread (bb:MemWatch, every 2 s), nothing else is shared.

#pragma once

#include <cstdint>
#include <cstdlib>

namespace BbGcBudget {
/// The collector's budget in bytes now; 0 when BB_GC_BUDGET_MB is not set (the driver's own
/// budget is used then). Starts the watcher thread at the first call.
std::uint64_t Bytes();
/// The system is short of memory: the collector frees textures idle for a few seconds, not 20.
bool Short();
/// The system is nearly out of memory (MemAvailable under 512 MB, swap over 80 % full or long
/// memory stalls): textures and VRAM copies idle for a second or two are freed (ds3-native).
bool Critical();
/// ds3-native: BB_STAGING_LEAN=1 (run-bionic.sh on devices under 10 GB): staging is kept as lean as when memory is
/// short, at all times. DS3's save load filled 600 MB of staging (248 MB of detiling blocks, 192 MB of upload blocks,
/// 156 MB of dedicated buffers) while 1.5 GB was still free, then ran out before the watcher saw memory get short.
inline bool StagingLean() {
    static const bool lean = [] {
        const char* env = std::getenv("BB_STAGING_LEAN");
        return env && env[0] == '1';
    }();
    return lean;
}
/// Short() or StagingLean(): what staging trims on.
inline bool StagingShort() {
    return StagingLean() || Short();
}
} // namespace BbGcBudget
