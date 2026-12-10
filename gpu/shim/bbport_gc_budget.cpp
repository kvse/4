// SPDX-License-Identifier: GPL-2.0-or-later
// bbport: the texture collector's memory budget, live (bbport_gc_budget.h).
//
// Rules (every 2 s, from /proc/meminfo; the memory pressure stall file /proc/pressure/memory too
// where an app may read it):
//   short:    MemAvailable < 1 GiB, or zram/swap more than 50 % used (or memory stalls: PSI "full"
//             avg10 >= 5): the budget steps down 256 MB, 512 MB when critical (MemAvailable <
//             512 MB, swap over 80 %, PSI full avg10 >= 15).
//   floor:    never below 1024 MB, and never below what the cache holds now / 0.8 (BbStats
//             gc_used_bytes): the budget never drops under the usage so far that recently used
//             textures would be evicted; only what is idle goes (the collector's idle time falls to
//             5 s while short), and the budget follows the usage down as that is freed.
//   relaxed:  MemAvailable > 2 GiB and swap under 40 % used, for 10 s in a row: +128 MB a step,
//             up to the start value, never above it.
//   between:  held.
// Changes are logged at most once every 5 s.
#include "bbport_gc_budget.h"
#include "bbport_uma.h"
#include "bbport_pageout.h"
#include "bbport_toggles.h"

#include <string>
#include <pthread.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>

namespace BbGcBudget {
namespace {
using u64 = std::uint64_t;
constexpr u64 MiB = 1ull << 20;
constexpr u64 FloorMiB = 1024;

std::atomic<u64> budget{0};      ///< bytes; 0: not set
std::atomic<bool> is_short{false};
std::atomic<bool> is_critical{false};
u64 start_bytes = 0;

struct Memory {
    u64 available = 0, swap_total = 0, swap_free = 0; ///< bytes
    bool have = false;
    double psi_full = -1.0; ///< PSI memory "full" avg10, -1: not readable
};

Memory Read() {
    Memory m;
    if (FILE* f = std::fopen("/proc/meminfo", "r")) {
        char line[128];
        int found = 0;
        while (std::fgets(line, sizeof(line), f) && found < 3) {
            unsigned long long kb;
            if (std::sscanf(line, "MemAvailable: %llu kB", &kb) == 1) {
                m.available = kb * 1024, ++found;
            } else if (std::sscanf(line, "SwapTotal: %llu kB", &kb) == 1) {
                m.swap_total = kb * 1024, ++found;
            } else if (std::sscanf(line, "SwapFree: %llu kB", &kb) == 1) {
                m.swap_free = kb * 1024, ++found;
            }
        }
        std::fclose(f);
        m.have = found == 3;
    }
    if (FILE* f = std::fopen("/proc/pressure/memory", "r")) {
        char line[160];
        while (std::fgets(line, sizeof(line), f)) {
            double avg10;
            if (std::sscanf(line, "full avg10=%lf", &avg10) == 1) {
                m.psi_full = avg10;
            }
        }
        std::fclose(f);
    }
    return m;
}

struct Process {
    u64 rss_anon = 0, rss_file = 0, rss_shmem = 0, swap = 0; ///< bytes
};

Process ReadProcess() {
    Process p;
    if (FILE* f = std::fopen("/proc/self/status", "r")) {
        char line[128];
        while (std::fgets(line, sizeof(line), f)) {
            unsigned long long kb;
            if (std::sscanf(line, "RssAnon: %llu kB", &kb) == 1) {
                p.rss_anon = kb * 1024;
            } else if (std::sscanf(line, "RssFile: %llu kB", &kb) == 1) {
                p.rss_file = kb * 1024;
            } else if (std::sscanf(line, "RssShmem: %llu kB", &kb) == 1) {
                p.rss_shmem = kb * 1024;
            } else if (std::sscanf(line, "VmSwap: %llu kB", &kb) == 1) {
                p.swap = kb * 1024;
            }
        }
        std::fclose(f);
    }
    return p;
}

// ds3-native: one line with where the memory is, every 10 s (every 4 s when memory is tight), so a
// log ending in a kill shows what grew. BB_MEMLOG=0 turns it off.
void LogBreakdown(const Memory& m, double swap_used, bool tight, bool critical, u64 budget_now) {
    const auto mb = [](u64 v) { return (unsigned long long)(v >> 20); };
    const auto load = [](const std::atomic<u64>& a) { return a.load(std::memory_order_relaxed); };
    const Process p = ReadProcess();
    const u64 dev_alloc = load(BbStats::device_alloc_bytes), dev_free = load(BbStats::device_free_bytes);
    const u64 device = dev_alloc > dev_free ? dev_alloc - dev_free : 0;
    const u64 vma_alloc = load(BbStats::vma_alloc_bytes), vma_free = load(BbStats::vma_free_bytes);
    const u64 vma = vma_alloc > vma_free ? vma_alloc - vma_free : 0;
    std::printf("Memory: process anon %llu + shmem %llu + file %llu MB, swapped %llu MB | system free "
                "%llu MB, swap %.0f%% of %llu MB%s | Vulkan %llu MB: VMA blocks %llu MB, images %llu MB (%llu textures, "
                "%llu MB as on PS4), game memory copies %llu MB (%llu unused), VRAM copies %llu MB "
                "(idle %llu), staging %llu MB; texture collector %llu of %llu MB%s\n",
                mb(p.rss_anon), mb(p.rss_shmem), mb(p.rss_file), mb(p.swap), mb(m.available),
                swap_used, mb(m.swap_total), m.psi_full >= 0.0 && m.psi_full >= 1.0 ? ", stalls" : "",
                mb(device), mb(vma), mb(load(BbStats::vk_image_bytes)),
                (unsigned long long)load(BbStats::live_images), mb(load(BbStats::live_image_bytes)),
                mb(load(BbStats::residency_alloc_bytes)), mb(load(BbStats::residency_unused_bytes)),
                mb(load(BbStats::vram_copy_bytes)), mb(load(BbStats::vram_idle_bytes)),
                mb(load(BbStats::staging_bytes)), mb(load(BbStats::gc_used_bytes)), mb(budget_now),
                critical ? " [critical]" : tight ? " [tight]" : "");
    std::fflush(stdout);
}

// ds3-native: where copy mode's copies come from and why unified memory did not share a binding, every breakdown:
// the arena by the binding class that made each block resident (duplicating game memory in RAM), and the refusals
// since the last line.
extern "C" void bbport_print_vulkan_buffers() __attribute__((weak)); // the video output driver (absent in tests)

void LogCopies() {
    using namespace BbUma;
    const auto mb = [](u64 v) { return (unsigned long long)(v >> 20); };
    const auto load = [](const std::atomic<u64>& a) { return a.load(std::memory_order_relaxed); };
    char arena[256];
    int at = 0;
    for (std::size_t c = 0; c < ClassCount; ++c) {
        const u64 dup = load(counters.arena_bytes[c][1]), gpu_only = load(counters.arena_bytes[c][0]);
        if (dup + gpu_only >= (1ull << 20) && at < (int)sizeof(arena) - 48) {
            at += std::snprintf(arena + at, sizeof(arena) - at, " %s %llu+%llu", ClassName(static_cast<Class>(c)),
                                mb(dup), mb(gpu_only));
        }
    }
    if (at == 0) std::snprintf(arena, sizeof(arena), " none");
    struct Last { u64 written, gpu_data, cross, mapping, dynamic, image, cls, bound, bound_bytes; };
    static Last last{};
    u64 cls = 0;
    for (const auto& c : counters.refused_class) cls += load(c);
    const Last now{load(counters.refused_written), load(counters.refused_gpu_data), load(counters.refused_cross),
                   load(counters.refused_mapping), load(counters.refused_dynamic), load(counters.refused_image), cls,
                   load(counters.direct_bindings), load(counters.direct_bytes)};
    std::printf("Memory copies: arena by class (MB duplicating game memory + GPU-only):%s | bindings since last line: "
                "%llu shared (%llu MB); not shared: %llu GPU-written, %llu over GPU data, %llu crossing a granule, "
                "%llu outside one mapping, %llu CPU-rewritten, %llu over a GPU image, %llu class off | never-written memory "
                "zero-filled on the GPU: %llu MB in all; game copies of uploads sent to zram: %llu MB (left in RAM as rewritten: %llu MB)\n",
                arena, (unsigned long long)(now.bound - last.bound), mb(now.bound_bytes - last.bound_bytes),
                (unsigned long long)(now.written - last.written), (unsigned long long)(now.gpu_data - last.gpu_data),
                (unsigned long long)(now.cross - last.cross), (unsigned long long)(now.mapping - last.mapping),
                (unsigned long long)(now.dynamic - last.dynamic), (unsigned long long)(now.image - last.image),
                (unsigned long long)(now.cls - last.cls), mb(load(BbStats::zero_fill_bytes)), mb(BbPageout::bytes.load(std::memory_order_relaxed)),
                mb(BbPageout::hot_skipped.load(std::memory_order_relaxed)));
    {
        // ds3-native: the copies duplicating game memory, by why their binding was not shared.
        static const char* const names[RefusalKinds] = {"other", "class off", "written within a granule",
                                                        "written over a granule", "crossing a granule (small)",
                                                        "crossing a granule (larger than one)", "over GPU data",
                                                        "CPU-rewritten"};
        std::string line;
        for (std::size_t r = 0; r < RefusalKinds; ++r) {
            const u64 bytes = load(arena_reason_bytes[r]);
            if (bytes >= (1ull << 20)) {
                line += (line.empty() ? " " : ", ") + std::string(names[r]) + " " + std::to_string(bytes >> 20);
            }
        }
        std::printf("Memory copies by why not shared (MB duplicating game memory):%s\n", line.empty() ? " none" : line.c_str());
    }
    std::fflush(stdout);
    last = now;
}

void Watch() {
    pthread_setname_np(pthread_self(), "bb:MemWatch");
    using clock = std::chrono::steady_clock;
    u64 current = start_bytes;
    int relaxed_steps = 0;
    u64 logged = current;
    auto last_log = clock::now() - std::chrono::seconds(10);
    const char* memlog_env = std::getenv("BB_MEMLOG");
    const bool memlog = !(memlog_env && memlog_env[0] == '0');
    auto last_breakdown = clock::now() - std::chrono::seconds(10);
    // ds3-native: BB_MEM_CRITICAL_MB / BB_MEM_TIGHT_MB (512 / 1024; run-bionic.sh: 800 / 1400 on devices under 10 GB,
    // where Android stopped DS3 with 260-450 MB still available). Checked every second while tight, 2 s otherwise.
    const auto mb_env = [](const char* name, u64 fallback) {
        const char* env = std::getenv(name);
        const u64 v = env && *env ? std::strtoull(env, nullptr, 10) : 0;
        return (v ? v : fallback) * MiB;
    };
    const u64 critical_below = mb_env("BB_MEM_CRITICAL_MB", 512), tight_below = mb_env("BB_MEM_TIGHT_MB", 1024);
    bool was_tight = false;
    while (true) {
        std::this_thread::sleep_for(std::chrono::milliseconds(was_tight ? 1000 : 2000));
        const Memory m = Read();
        if (!m.have) {
            continue;
        }
        const double swap_used =
            m.swap_total ? double(m.swap_total - std::min(m.swap_free, m.swap_total)) /
                               double(m.swap_total) * 100.0
                         : 0.0;
        const bool critical = m.available < critical_below || swap_used > 80.0 || m.psi_full >= 15.0;
        const bool tight = critical || m.available < tight_below || swap_used > 50.0 ||
                           m.psi_full >= 5.0;
        was_tight = tight;
        const bool relaxed = m.available > 2048 * MiB && swap_used < 40.0 &&
                             (m.psi_full < 0.0 || m.psi_full < 1.0);
        u64 next = current;
        if (tight) {
            relaxed_steps = 0;
            const u64 used = BbStats::gc_used_bytes.load(std::memory_order_relaxed);
            // Not below the floor, nor below the usage / 0.8 (nor above where it is). ds3-native: when critical, the
            // usage floor goes: textures used recently are evicted and loaded again rather than Android killing
            // the game (8 GB devices ran out at character creation with the cache over its limit).
            const u64 usage_floor = critical ? 0 : used / 4 * 5;
            const u64 floor_bytes = std::min(current, std::max(FloorMiB * MiB, usage_floor));
            const u64 step = (critical ? 512 : 256) * MiB;
            next = current > floor_bytes + step ? current - step : floor_bytes;
        } else if (relaxed) {
            if (++relaxed_steps >= 5 && current < start_bytes) {
                next = std::min(start_bytes, current + 128 * MiB);
            }
        } else {
            relaxed_steps = 0;
        }
        if (next != current) {
            current = next;
            budget.store(current, std::memory_order_relaxed);
        }
        is_short.store(tight || current < start_bytes, std::memory_order_relaxed);
        if (critical != is_critical.load(std::memory_order_relaxed)) {
            is_critical.store(critical, std::memory_order_relaxed);
            std::printf("Memory: %s (MemAvailable %llu MB, swap %.0f%% used)\n",
                        critical ? "critical, freeing anything idle for 2 s"
                                 : "no longer critical",
                        (unsigned long long)(m.available >> 20), swap_used);
        }
        const auto now = clock::now();
        if (memlog && now - last_breakdown >= std::chrono::seconds(tight ? 4 : 10)) {
            LogBreakdown(m, swap_used, tight, critical, current);
            LogCopies();
            if (bbport_print_vulkan_buffers) bbport_print_vulkan_buffers();
            last_breakdown = now;
        }
        if (current != logged && now - last_log >= std::chrono::seconds(5)) {
            std::printf("Texture cache: memory budget %llu -> %llu MB (MemAvailable %llu MB, swap "
                        "%.0f%% of %llu MB used%s)\n",
                        (unsigned long long)(logged >> 20), (unsigned long long)(current >> 20),
                        (unsigned long long)(m.available >> 20), swap_used,
                        (unsigned long long)(m.swap_total >> 20),
                        m.psi_full >= 5.0 ? ", memory stalls" : "");
            std::fflush(stdout);
            logged = current;
            last_log = now;
        }
    }
}
} // namespace

u64 Bytes() {
    static const bool started = [] {
        const char* env = std::getenv("BB_GC_BUDGET_MB");
        const u64 mb = env && *env ? std::strtoull(env, nullptr, 10) : 0;
        if (mb == 0) {
            return false;
        }
        start_bytes = mb * MiB;
        budget.store(start_bytes, std::memory_order_relaxed);
        const char* adapt = std::getenv("BB_GC_ADAPT");
        if (!(adapt && adapt[0] == '0') && start_bytes > FloorMiB * MiB) {
            std::thread(Watch).detach();
        }
        return true;
    }();
    return started ? budget.load(std::memory_order_relaxed) : 0;
}

bool Short() {
    return is_short.load(std::memory_order_relaxed);
}

bool Critical() {
    return is_critical.load(std::memory_order_relaxed);
}
} // namespace BbGcBudget
