/* SPDX-License-Identifier: GPL-2.0-or-later
 * ds3-native: PS4 system functions Dark Souls III imports that Bloodborne never did.
 * Names are matched as bb-prepare writes them: "NID#<suffix>" in the eboot's numbering (rewritten by
 * runtime.c's ds3_canonical), or "NID#<library name>" for a library only libc.prx/libSceFios2.prx imports. */
#include "runtime.h"

#include <stdint.h>
#include <string.h>

/* sceLibcHeapGetTraceInfo (libSceLibcInternalExt): libc.prx asks, while it starts, where the heap tracer's
 * tables are. No tracer runs here: an empty atomic-id mask and an empty mstate table. */
typedef struct {
    uint64_t size;                   /* in: sizeof this struct */
    uint32_t flag;
    uint32_t get_segment_info;
    uint64_t *mspace_atomic_id_mask;
    uint64_t *mstate_table;
} Ds3HeapTraceInfo;

static uint64_t heap_atomic_id_mask;
static uint64_t heap_mstate_table[64];

static ABI int32_t ds3_libc_heap_get_trace_info(Ds3HeapTraceInfo *info) {
    if (!info) return (int32_t)0x80020016; /* EINVAL */
    if (info->size != sizeof(*info)) return (int32_t)0x80020016;
    info->flag = 0;
    info->get_segment_info = 0;
    info->mspace_atomic_id_mask = &heap_atomic_id_mask;
    info->mstate_table = heap_mstate_table;
    return 0;
}

uintptr_t runtime_ds3_resolve(const char *name) {
    static const struct { const char *name; void *function; } table[] = {
        {"NWtTN10cJzE#libSceLibcInternalExt", (void *)ds3_libc_heap_get_trace_info},
    };
    for (size_t i = 0; i < sizeof(table) / sizeof(*table); ++i)
        if (!strcmp(name, table[i].name)) return (uintptr_t)table[i].function;
    return 0;
}
