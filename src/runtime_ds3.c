/* SPDX-License-Identifier: GPL-2.0-or-later
 * ds3-native: PS4 system functions Dark Souls III imports that Bloodborne never did (tools/ds3/import_coverage.py
 * lists them). Names are matched as bb-prepare writes them: "NID#<suffix>" in the eboot's numbering (rewritten by
 * runtime.c's ds3_canonical), or "NID#<library name>" for a library only libc.prx/libSceFios2.prx imports, so the
 * table below is matched on the NID part alone.
 *
 * Signatures, structure layouts and error codes follow the PS4 SDK as shadPS4 (GPL-2.0-or-later) documents them.
 * Online services (PSN: NpTus, word filter, WebApi, commerce) report "signed out": this port runs offline. */
#define _GNU_SOURCE
#include "runtime.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/select.h>
#include <time.h>
#include <zlib.h>

#define KERNEL_EINVAL ((int32_t)0x80020016)
#define KERNEL_EFAULT ((int32_t)0x8002000E)
#define KERNEL_ESRCH ((int32_t)0x80020003)
#define NP_SIGNED_OUT ((int32_t)0x80550006)
#define NETCTL_NOT_CONNECTED ((int32_t)0x80412108)
#define APPCONTENT_NOT_FOUND ((int32_t)0x80D90005)
#define ZLIB_NOT_FOUND ((int32_t)0x81120002)
#define ZLIB_FAULT ((int32_t)0x8112000E)
#define ZLIB_INVALID ((int32_t)0x81120016)
#define ZLIB_NOSPACE ((int32_t)0x8112001C)
#define ZLIB_NOT_INITIALIZED ((int32_t)0x81120032)

static void ds3_note(const char *what) {
    printf("Runtime: %s\n", what);
    fflush(stdout);
}

/* ---- libc internal ---- */

/* sceLibcHeapGetTraceInfo (libSceLibcInternalExt): libc.prx asks, while it starts, where the heap tracer's
 * tables are. No tracer runs here: an empty atomic-id mask and an empty mstate table. */
typedef struct {
    uint64_t size;                   /* in: sizeof this struct */
    uint32_t flag;
    uint32_t get_segment_info;
    uint64_t *mspace_atomic_id_mask;
    uint64_t *mstate_table;
} HeapTraceInfo;
static uint64_t heap_atomic_id_mask;
static uint64_t heap_mstate_table[64];
static ABI int32_t libc_heap_get_trace_info(HeapTraceInfo *info) {
    if (!info || info->size != sizeof(*info)) return KERNEL_EINVAL;
    info->flag = 0;
    info->get_segment_info = 0;
    info->mspace_atomic_id_mask = &heap_atomic_id_mask;
    info->mstate_table = heap_mstate_table;
    return 0;
}

/* gmtime_s(const time_t *, struct tm *) (C11 Annex K order: time first): the guest's struct tm is the FreeBSD
 * layout, nine ints then tm_gmtoff and tm_zone, the same as Bionic's on arm64. Returns 0 or EINVAL (22). */
static ABI int32_t libc_gmtime_s(const int64_t *timer, struct tm *out) {
    if (!timer || !out) return 22;
    time_t t = (time_t)*timer;
    return gmtime_r(&t, out) ? 0 : 22;
}

/* Need_sceLibcInternal: a data symbol whose presence is all that is checked. */
static uint64_t need_libc_internal = 1;

/* ---- kernel ---- */

static ABI int32_t kernel_get_cpumode(void) { return 0; }   /* 6 CPU cores for the game, as on a PS4 */
static ABI int32_t kernel_is_neo_mode(void) { return 0; }   /* a base PS4, not a PS4 Pro */

/* The .eh_frame_hdr of a loaded module, found by its header (version 1, eh_frame_ptr pcrel|sdata4, fde_count udata4,
 * table datarel|sdata4) and checked against the module's bounds; then .eh_frame's size by walking its records. */
typedef struct { uintptr_t start, hdr, frame; uint64_t frame_size; int valid; } EhInfo;
static EhInfo eh_cache[17];
static pthread_mutex_t eh_lock = PTHREAD_MUTEX_INITIALIZER;
static void find_eh_frame(int index, uintptr_t start, uint64_t size, EhInfo *out) {
    memset(out, 0, sizeof(*out));
    out->start = start;
    const unsigned char *p = (const unsigned char *)start;
    for (uint64_t off = 0; off + 16 <= size; off += 4) {
        if (p[off] != 1 || p[off + 1] != 0x1b || p[off + 2] != 0x03 || p[off + 3] != 0x3b) continue;
        int32_t frame_rel; uint32_t count; int32_t first_pc;
        memcpy(&frame_rel, p + off + 4, 4);
        memcpy(&count, p + off + 8, 4);
        if (!count || count > 4000000 || off + 12 + (uint64_t)count * 8 > size) continue;
        memcpy(&first_pc, p + off + 12, 4);
        int64_t frame = (int64_t)off + 4 + frame_rel, pc = (int64_t)off + first_pc;
        if (frame < 0 || (uint64_t)frame >= size || pc < 0 || (uint64_t)pc >= size) continue;
        out->hdr = start + off;
        out->frame = start + (uint64_t)frame;
        uint64_t q = (uint64_t)frame;
        while (q + 4 <= size) {           /* CIE/FDE records up to the zero terminator */
            uint32_t len; memcpy(&len, p + q, 4);
            if (!len) { q += 4; break; }
            if (len == 0xffffffffu) break;  /* 64-bit records: not used by the PS4 toolchain */
            q += 4 + (uint64_t)len;
        }
        out->frame_size = q > (uint64_t)frame ? q - (uint64_t)frame : 0;
        out->valid = 1;
        printf("Runtime: module %d unwind tables: .eh_frame_hdr +0x%llx, .eh_frame +0x%llx (%llu bytes), %u FDEs\n",
               index, (unsigned long long)off, (unsigned long long)frame, (unsigned long long)out->frame_size, count);
        return;
    }
    printf("Runtime: module %d: no .eh_frame_hdr found\n", index);
}

typedef struct {
    uint64_t st_size;
    char name[256];
    uint64_t eh_frame_hdr_addr, eh_frame_addr, eh_frame_size, seg0_addr, seg0_size;
} ModuleInfoForUnwind;
static ABI int32_t kernel_get_module_info_for_unwind(uint64_t address, int32_t flags, ModuleInfoForUnwind *info) {
    if ((uint32_t)flags - 1 >= 2) { if (info) memset(info, 0, sizeof(*info)); return KERNEL_EINVAL; }
    if (!info) return KERNEL_EFAULT;
    if (info->st_size < sizeof(*info)) return KERNEL_EINVAL;
    uintptr_t start; uint64_t size;
    int index = probe_module_bounds((uintptr_t)address, &start, &size);
    if (index < 0 || index >= (int)(sizeof(eh_cache) / sizeof(*eh_cache))) {
        uint64_t keep = info->st_size; memset(info, 0, sizeof(*info)); info->st_size = keep;
        return KERNEL_ESRCH;
    }
    pthread_mutex_lock(&eh_lock);
    if (eh_cache[index].start != start) find_eh_frame(index, start, size, &eh_cache[index]);
    EhInfo eh = eh_cache[index];
    pthread_mutex_unlock(&eh_lock);
    uint64_t keep = info->st_size;
    memset(info, 0, sizeof(*info));
    info->st_size = keep;
    snprintf(info->name, sizeof(info->name), "%s", index == 0 ? "eboot.bin" : index == 1 ? "libc.prx" : "libSceFios2.prx");
    info->eh_frame_hdr_addr = eh.hdr;
    info->eh_frame_addr = eh.frame;
    info->eh_frame_size = eh.frame_size;
    info->seg0_addr = start;
    info->seg0_size = size;
    return eh.valid ? 0 : KERNEL_ESRCH;
}
static ABI int32_t kernel_internal_memory_get_module_segment_info(void *info) { (void)info; return KERNEL_ESRCH; }

/* Time zone from the device: minutes west of UTC and the daylight saving offset. */
typedef struct { int32_t tz_minuteswest, tz_dsttime; } KernelTimezone;
typedef struct { int64_t t; uint32_t west_sec, dst_sec; } KernelTimesec;
static void local_offsets(time_t t, int32_t *west_sec, int32_t *dst_sec) {
    struct tm tm;
    localtime_r(&t, &tm);
    int32_t dst = tm.tm_isdst > 0 ? 3600 : 0;
    *west_sec = (int32_t)(-tm.tm_gmtoff) + dst;  /* standard time's offset */
    *dst_sec = dst;
}
static ABI int32_t kernel_convert_utc_to_localtime(int64_t utc, int64_t *local, KernelTimesec *st, uint64_t *dst_out) {
    int32_t west, dst;
    local_offsets((time_t)utc, &west, &dst);
    if (local) *local = utc - west + dst;
    if (st) { st->t = utc; st->west_sec = (uint32_t)west; st->dst_sec = (uint32_t)dst; }
    if (dst_out) *dst_out = (uint64_t)dst;
    return 0;
}
static ABI int32_t kernel_convert_localtime_to_utc(int64_t local, int64_t dst_hint, int64_t *utc, KernelTimezone *tz, int32_t *dst_out) {
    (void)dst_hint;
    int32_t west, dst;
    local_offsets((time_t)local, &west, &dst);
    if (tz) { tz->tz_minuteswest = west / 60; tz->tz_dsttime = dst / 60; }
    if (utc) *utc = local + west - dst;
    if (dst_out) *dst_out = dst;
    return 0;
}

/* ---- POSIX ---- */

/* select(): the game's descriptors are not host descriptors; nothing is ever ready (sockets stay offline). */
static ABI int32_t posix_select(int32_t n, void *r, void *w, void *e, const struct timeval *timeout) {
    (void)n; (void)r; (void)w; (void)e; (void)timeout;
    return 0;
}

/* ---- zlib (libSceZlib): synchronous here; a request completes before sceZlibInflate returns ---- */

static pthread_mutex_t zlib_lock = PTHREAD_MUTEX_INITIALIZER;
static int zlib_ready;
static uint64_t zlib_next_id = 1;
typedef struct { uint64_t id; uint32_t length; int32_t status; int used; } ZlibResult;
static ZlibResult zlib_results[64];
static ABI int32_t zlib_initialize(const void *buffer, uint32_t length) {
    (void)buffer; (void)length;
    pthread_mutex_lock(&zlib_lock); zlib_ready = 1; pthread_mutex_unlock(&zlib_lock);
    return 0;
}
static ABI int32_t zlib_finalize(void) {
    pthread_mutex_lock(&zlib_lock); zlib_ready = 0; memset(zlib_results, 0, sizeof(zlib_results)); pthread_mutex_unlock(&zlib_lock);
    return 0;
}
static ABI int32_t zlib_inflate(const void *src, uint32_t src_len, void *dst, uint32_t dst_len, uint64_t *request_id) {
    if (!src || !dst || !request_id || !src_len || !dst_len) return ZLIB_FAULT;
    pthread_mutex_lock(&zlib_lock);
    if (!zlib_ready) { pthread_mutex_unlock(&zlib_lock); return ZLIB_NOT_INITIALIZED; }
    uint64_t id = zlib_next_id++;
    pthread_mutex_unlock(&zlib_lock);
    uLongf out = dst_len;
    void *guard = runtime_memory_io_begin((uintptr_t)dst, dst_len);
    int z = uncompress((Bytef *)dst, &out, (const Bytef *)src, src_len);
    runtime_memory_io_end(guard);
    int32_t status = z == Z_OK ? 0 : z == Z_BUF_ERROR ? ZLIB_NOSPACE : ZLIB_INVALID;
    pthread_mutex_lock(&zlib_lock);
    ZlibResult *slot = &zlib_results[id % (sizeof(zlib_results) / sizeof(*zlib_results))];
    slot->id = id; slot->length = (uint32_t)out; slot->status = status; slot->used = 1;
    pthread_mutex_unlock(&zlib_lock);
    *request_id = id;
    return 0;
}
static ABI int32_t zlib_wait_for_done(uint64_t *request_id, const uint32_t *timeout) {
    (void)timeout;
    if (!request_id) return ZLIB_FAULT;
    pthread_mutex_lock(&zlib_lock);
    int32_t r = ZLIB_NOT_FOUND;
    for (size_t i = 0; i < sizeof(zlib_results) / sizeof(*zlib_results); ++i)
        if (zlib_results[i].used) { *request_id = zlib_results[i].id; r = 0; break; }  /* every request is done */
    pthread_mutex_unlock(&zlib_lock);
    return r;
}
static ABI int32_t zlib_get_result(uint64_t request_id, uint32_t *dst_length, int32_t *status) {
    if (!dst_length || !status) return ZLIB_FAULT;
    pthread_mutex_lock(&zlib_lock);
    ZlibResult *slot = &zlib_results[request_id % (sizeof(zlib_results) / sizeof(*zlib_results))];
    int32_t r = ZLIB_NOT_FOUND;
    if (slot->used && slot->id == request_id) { *dst_length = slot->length; *status = slot->status; slot->used = 0; r = 0; }
    pthread_mutex_unlock(&zlib_lock);
    return r;
}

/* ---- PlayGo, AppContent add-ons, disc map, coredump ---- */

typedef struct { uint64_t progress_size, total_size; } PlayGoProgress;
static ABI int32_t playgo_prefetch(int32_t handle, const uint16_t *chunks, uint32_t count) { (void)handle; (void)chunks; (void)count; return 0; }
static ABI int32_t playgo_get_progress(int32_t handle, const uint16_t *chunks, uint32_t count, PlayGoProgress *out) {
    (void)handle; (void)chunks; (void)count;
    if (out) { out->progress_size = 1; out->total_size = 1; }  /* everything is installed */
    return 0;
}
static ABI int32_t appcontent_addcont_mount(uint32_t service_label, const void *entitlement, void *mount_point) {
    (void)service_label; (void)entitlement; (void)mount_point;
    ds3_note("AppContent: add-on mount requested; no add-ons are mounted (offline base game)");
    return APPCONTENT_NOT_FOUND;
}
static ABI int32_t appcontent_addcont_unmount(const void *mount_point) { (void)mount_point; return APPCONTENT_NOT_FOUND; }
static ABI int32_t discmap_request_to_block_range_without_bitmap(const char *path, int64_t offset, int64_t size,
                                                                int32_t *flags, int32_t *r1, int32_t *r2) {
    (void)path; (void)offset; (void)size;
    if (flags) *flags = 0;
    if (r1) *r1 = 0;
    if (r2) *r2 = 0;
    return 0;
}
static ABI int32_t coredump_write_user_data(const void *data, uint64_t size) { (void)data; (void)size; return 0; }

/* ---- online services: offline ---- */

static ABI int32_t np_signed_out(void) { return NP_SIGNED_OUT; }
static ABI int32_t np_ok(void) { return 0; }
static ABI int32_t netctl_get_result(int32_t event, int32_t *result) { (void)event; if (result) *result = NETCTL_NOT_CONNECTED; return 0; }

/* ---- libSceJson2 (sce::Json): used for online data. A parser that always fails and values that are always empty:
 * the game never gets JSON here. Methods take `this` first; constructors and destructors leave the object alone. */
static uint64_t json_empty[64];   /* an empty Value / String for the accessors that return references */
static ABI void json_noop(void *self) { (void)self; }
static ABI void json_notify_error(void *self, int32_t code, uint64_t size, void *user) { (void)self; (void)code; (void)size; (void)user; }
static ABI int32_t json_initialize(void *self, const void *param) { (void)self; (void)param; return 0; }
static ABI int32_t json_parse(void *value, void *reader, void *user) { (void)value; (void)reader; (void)user; return KERNEL_EINVAL; }
static ABI void *json_index(const void *self, uint64_t key) { (void)self; (void)key; return json_empty; }
static ABI uint64_t json_count(const void *self) { (void)self; return 0; }
static ABI void *json_get_string(const void *self) { (void)self; return json_empty; }
static ABI const char *json_c_str(const void *self) { (void)self; return ""; }
static ABI uint64_t json_get_uinteger(const void *self) { (void)self; return 0; }

uintptr_t runtime_ds3_resolve(const char *name) {
    static const struct { const char *nid; void *function; } table[] = {
        /* libc internal */
        {"NWtTN10cJzE", (void *)libc_heap_get_trace_info},       /* sceLibcHeapGetTraceInfo */
        {"5bBacGLyLOs", (void *)libc_gmtime_s},                  /* gmtime_s */
        {"ZT4ODD2Ts9o", (void *)&need_libc_internal},   /* Need_sceLibcInternal (data) */
        /* kernel */
        {"VOx8NGmHXTs", (void *)kernel_get_cpumode},             /* sceKernelGetCpumode */
        {"WslcK1FQcGI", (void *)kernel_is_neo_mode},             /* sceKernelIsNeoMode */
        {"RpQJJVKTiFM", (void *)kernel_get_module_info_for_unwind}, /* sceKernelGetModuleInfoForUnwind */
        {"-YTW+qXc3CQ", (void *)kernel_internal_memory_get_module_segment_info},
        {"-o5uEDpN+oY", (void *)kernel_convert_utc_to_localtime},  /* sceKernelConvertUtcToLocaltime */
        {"0NTHN1NKONI", (void *)kernel_convert_localtime_to_utc},  /* sceKernelConvertLocaltimeToUtc */
        /* POSIX */
        {"T8fER+tIGgk", (void *)posix_select},                   /* select */
        /* zlib */
        {"m1YErdIXCp4", (void *)zlib_initialize}, {"6na+Sa-B83w", (void *)zlib_finalize},
        {"TLar1HULv1Q", (void *)zlib_inflate}, {"uB8VlDD4e0s", (void *)zlib_wait_for_done},
        {"2eDcGHC0YaM", (void *)zlib_get_result},
        /* PlayGo, AppContent, disc map, coredump */
        {"-Q1-u1a7p0g", (void *)playgo_prefetch}, {"-RJWNMK3fC8", (void *)playgo_get_progress},
        {"VANhIWcqYak", (void *)appcontent_addcont_mount}, {"3rHWaV-1KC4", (void *)appcontent_addcont_unmount},
        {"fJgP+wqifno", (void *)discmap_request_to_block_range_without_bitmap},
        {"Dbbkj6YHWdo", (void *)coredump_write_user_data},
        /* NetCtl, NpTus, NpTss, word filter, WebApi, commerce dialog: offline */
        {"0cBgduPRR+M", (void *)netctl_get_result},
        {"sRVb2Cf0GHg", (void *)np_signed_out}, {"3bh2aBvvmvM", (void *)np_signed_out},  /* create title ctx / request */
        {"DS2yu3Sjj1o", (void *)np_signed_out}, {"t7b6dmpQNiI", (void *)np_signed_out},  /* TSS get data, poll */
        {"2eq1bMwgZYo", (void *)np_ok}, {"CcIH40dYS88", (void *)np_ok}, {"H3uq7x0sZOI", (void *)np_ok},
        {"r9BgI0PfJZg", (void *)np_signed_out}, {"IEB+vgVoQbw", (void *)np_signed_out},  /* word filter ctx / request */
        {"Jj4mkpFO2gE", (void *)np_signed_out}, {"ur5SShyG0dk", (void *)np_signed_out},
        {"PYFS1H70bDs", (void *)np_ok}, {"t0P5z5yuFPA", (void *)np_ok},
        {"KjNeZ-29ysQ", (void *)np_signed_out},                  /* sceNpWebApiSendRequest2 */
        {"NU3ckGHMFXo", (void *)np_ok},                          /* sceNpCommerceDialogClose */
        /* sce::Json (libSceJson2) */
        {"-hJRce8wn1U", (void *)json_noop}, {"OcAgPxcq5Vk", (void *)json_noop},          /* MemAllocator ctor/dtor */
        {"i-XwZjw0OOY", (void *)json_notify_error},
        {"cK6bYHf-Q5E", (void *)json_noop}, {"RujUxbr3haM", (void *)json_noop},          /* Initializer ctor/dtor */
        {"Cxwy7wHq4J0", (void *)json_initialize},
        {"qBMjqyBn3OM", (void *)json_noop}, {"WTtYf+cNnXI", (void *)json_noop},          /* Value ctor/dtor */
        {"FIjXN2TkuTs", (void *)json_noop},                                             /* Value::clear */
        {"HwDt5lD9Bfo", (void *)json_index}, {"XlWbvieLj2M", (void *)json_index},
        {"RBw+4NukeGQ", (void *)json_count}, {"epJ6x2LV0kU", (void *)json_get_string},
        {"L1KAkYWml-M", (void *)json_c_str}, {"sn4HNCtNRzY", (void *)json_get_uinteger},
        {"itqj2YmuAa8", (void *)json_parse},
    };
    const char *hash = strchr(name, '#');
    size_t n = hash ? (size_t)(hash - name) : strlen(name);
    for (size_t i = 0; i < sizeof(table) / sizeof(*table); ++i)
        if (strlen(table[i].nid) == n && !strncmp(name, table[i].nid, n)) return (uintptr_t)table[i].function;
    return 0;
}
