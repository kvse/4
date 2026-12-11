<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
# ds3-native: Dark Souls III runtime (ds3 branch)

This fork of Bloodborne-Android (by ducvd89) is being turned into a dedicated Dark Souls III port, known
internally as **ds3-native** (Android package `com.ds3.native`). It is a modified
version, not an official release of that project. No game files or code built from them belong in this repository.

Target: DARK SOULS III: The Fire Fades Edition, EU `CUSA07439`, update 01.03. The native code (`libbbaot.so`,
ABI version 2) comes from the DS3 fork of the Rebuild Tool, `kvse/3` branch `ds3` (now the `tools/recomp` submodule).
Test device: AYN Thor (Snapdragon 8 Gen 2, Adreno 740).

## Import coverage

`python3 -I tools/ds3/import_coverage.py <game folder>` matches DS3's imports (eboot.bin, libc.prx, libSceFios2.prx)
with what this runtime implements: the names in every `RuntimeExport` table (NIDs computed from them) and the NIDs
the GPU layer registers from shadPS4 (`LIB_FUNCTION`, the files `gpu/CMakeLists.txt` builds).

621 host imports, **455 implemented (73%)**, 166 missing:

| library | DS3 | have | missing |
|---|---|---|---|
| libkernel | 131 | 59 | 72 |
| libScePosix | 33 | 8 | 25 |
| libSceJson2 | 16 | 0 | 16 |
| libSceLibcInternal | 16 | 1 | 15 |
| libSceNpTus | 7 | 0 | 7 |
| libSceNpUtility | 13 | 7 | 6 |
| libSceAppContent | 5 | 0 | 5 |
| libSceZlib | 5 | 0 | 5 |
| libSceSaveData | 12 | 8 | 4 |
| libSceSysmodule | 3 | 0 | 3 |
| libScePlayGo | 7 | 5 | 2 |
| 7 others | 7 | 0 | 1 each |

Complete: libSceGnmDriver (110, through shadPS4's GnmDriver), libSceVideoOut, libSceAvPlayer, libSceNet, libScePad,
libSceAjm, libSceAudioOut, libSceRtc, every libSceNp* except NpTus/NpUtility/NpCommerce/NpWebApi.

Unlike Bloodborne, which links libGnm statically and writes its own PM4, DS3 calls libSceGnmDriver; the GPU layer
already registers shadPS4's GnmDriver (254 functions), so this path exists but Bloodborne never exercised it.

## Import suffixes

The runtime matches scoped names (`NID#library#module`). The letters are the main eboot's numbering (bb-prepare
rewrites libc's and Fios2's imports into it), and DS3's differ from Bloodborne's: libc is `#u#u` (Bloodborne `#q#q`),
libkernel `#t#J` (`#p#J`), and 17 other libraries are shifted. `src/ds3_suffixes.inc` maps them and
`runtime_resolve` rewrites every name first (`ds3_canonical`). The GPU layer matches bare NIDs and needs no mapping.

## Bloodborne-specific code still in place

- `src/runtime_savedata.c` `bloodborne_sound_hack`: Bloodborne-only (title list), inactive for DS3. Keep it off.
- `src/runtime_patches.c`, `src/runtime_atlas.c`, `cpu/guest_cpu_aot_hooks.inc` users: Bloodborne addresses
  (Hunter's Atlas, patches, hooks): must stay off for DS3.
- `src/runtime_content.c`: Bloodborne's add-on data handling.
- Android frontend (`tools/android/frontend`, package `com.ducvd89.bloodborne`): `GameCheck.java` (title IDs, 1.09),
  mods, online servers, branding.
- `scripts/game_check.py`, `launcher/`, `tests/` expect Bloodborne.

## First run on the AYN Thor (2026-12-09, build b4c69e2)

The game image prepared on the phone (same as on PC), the AOT library loaded and checked (175,542 units, 2 without
native code), Vulkan started on Turnip Gen8 V39 / Adreno 740, the Bloodborne guards refused DS3's bytes and stayed out.
Then libc.prx's start stopped at its first missing import: `NWtTN10cJzE#libSceLibcInternalExt`
(`sceLibcHeapGetTraceInfo`, called from libc.prx +0x67811), before the game's entry ran. The Thor reported 7 GB RAM.

Since then: `src/runtime_ds3.c` (functions Bloodborne never imported) has `sceLibcHeapGetTraceInfo`, and
`BB_UNRESOLVED=continue` (the default for now) logs each missing import once to stdout and `logs/missing-imports.log`,
returns 0 and goes on (`BB_UNRESOLVED=stop`: stop at the first, as before).

## Missing functions in one batch (2026-12-09)

The first coverage count (73%) only saw functions registered by name. Counting the NIDs the runtime matches as
literal scoped strings too, 564 of DS3's 621 host imports were already there; `src/runtime_ds3.c` now has the other
57 (and `runtime_savedata.c` the SaveDataMemory "2" calls), so **all 621 resolve**:

- kernel: sceKernelGetCpumode (6-core mode), sceKernelIsNeoMode (base PS4), sceKernelGetModuleInfoForUnwind (finds
  each module's .eh_frame_hdr by its header and walks .eh_frame for its size; `probe_module_bounds` in probe.c gives
  the module), UTC/local time conversion from the device time zone;
- zlib: sceZlibInitialize/Inflate/WaitForDone/GetResult/Finalize, synchronous (`uncompress`, links `-lz`);
- save data: Setup/Get/SetSaveDataMemory2 over the existing SaveDataMemory blob; TransferringMount: not found;
- PlayGo (everything installed), add-on mount (none: offline base game), disc map, coredump, gmtime_s,
  Need_sceLibcInternal (data), select (nothing ready);
- online (NpTus, NpTss, word filter, WebApi, NetCtl result, commerce dialog): signed out / not connected;
- sce::Json (libSceJson2): the parser always fails and values are empty (only online data uses it).

Host tests: zlib round trip through the guest API, UTC -> local -> UTC, the unwind lookup on a synthetic module.

## Main menu reached (2026-12-09, build 8beecd8 + the jump-table library)

DS3 booted to its main menu on the Thor. Creating a save failed: `sceSaveDataInitialize3` and `sceSaveDataMount2`
were implemented by name but unreachable, because `runtime_symbol` only knew the NIDs Bloodborne imported
(`import_names.inc`), so the game wrote to `/userdata0010` with no mount. `tools/ds3/gen_import_names.py` writes
`src/ds3_import_names.inc` (6 save-data names, the SaveDataMemory2 calls among them), which `runtime_symbol` searches
after Bloodborne's table.

Resolution: DS3's graphics init (+0x1800cc3) reads the settings `SPRJ.WIN64.frameBufferW/H` (UTF-16 keys at
+0x413d338/+0x413d368) through +0x1fd6d60 with the values at +0x4a1efb0/+0x4a1efb4 as defaults (1920, 1080), writes
the result back, sets the UI scale to w/1280 and h/720 (+0x4a1efb8) and the output size (+0x4a1efc0). The retail game
has no such settings, so `probe.c` (`ds3_framebuffer_patch`) writes `DS3_FRAMEBUFFER` (run-bionic.sh's scene size,
e.g. 1280x720) into the defaults before any game code runs, when they still hold 1920/1080: a data patch, nothing for
the AOT library. Untested on the device as of this commit.

## App identity and signing

- Package `com.ds3.native`, label "Dark Souls III", versionCode fixed at 1 (any build installs over any other, older
  or newer), versionName `<version>-test.<commit>` for CI builds.
- Signed with the fixed ds3-native key (PKCS12, alias `ds3-native`, certificate SHA-256 83:2A:AA:80:...:39:12:B3)
  from the repository secrets `DS3_KEYSTORE_BASE64` and `DS3_KEYSTORE_PASSWORD`; CI stops without them.

## Next

1. Boot DS3 with the runtime and log the unresolved imports it hits first (`unresolved` in `src/probe.c`).
2. Implement the missing imports in the order DS3 reaches them: libkernel and libScePosix first.
3. Frontend: accept CUSA07439 01.03, new package name and branding.

## Memory log and 8 GB caps

- Every 10 s (every 4 s when memory is tight) the log gets a `Memory:` line: the process's own
  anonymous, shared and file-backed memory and how much of it is swapped, what the system has free,
  Vulkan device memory, live images, the texture cache against its budget, VRAM copies (and how much
  of them is idle) and staging. `BB_MEMLOG=0` turns it off.
- When memory is critical (MemAvailable under 512 MB, swap over 80 % or long stalls) the log says
  so, and textures and VRAM copies idle for 2 s are freed instead of 5/20 s.
- On devices under 10 GB the VRAM copy cap defaults to 256 MB (512 elsewhere) and idle copies go
  after 8 s (20 s elsewhere). The settings and the environment still override both.

## Shared memory for more buffer types (2026-12-09)

- Unified memory v2 now shares index, vertex, indirect, texel and storage buffers (was index and
  vertex): the GPU reads them where the game wrote them instead of from a second copy in GPU memory
  (~1 GB of "VRAM copies" at character creation on the Thor). Constant buffers stay copies (the game
  rewrites them every frame). `bbport.ini` `uma_classes=index,vertex` goes back to the old set.
- One binding in 512 is verified (`BB_UMA_VERIFY=512`): a `UMA verify` mismatch in the log means the
  game changed data while the GPU read it, the first thing to look at if something renders wrong.
- The game is told the PS4's 5056 MB of direct memory again: Bloodborne's texture-pack check took DS3's
  own map textures for a pack and reported 9152 MB (`BB_LARGE_HEAPS=1` forces the larger heaps).
- The `Memory:` line shows the real Vulkan image size, the textures' PS4 size, and the game-memory
  copies in GPU memory (arena).

## Staging buffers (2026-12-09)

The VMA buffers by kind at DS3's character creation: `StagingBufferPool:Dedicated 800 MiB (2)` of 1032 MiB (images 58 MB):
two one-off upload buffers of ~400 MiB (UploadCopies stages a whole batch of game-memory copies at once), kept 3000
frames after their last use. A dedicated staging buffer of 64 MiB or more now goes after 60 idle frames, and as soon as
the GPU is done with it while memory is short.

## Long copy region lists (2026-12-09)

Loading a save (and character creation, once the staging buffers no longer filled memory) stopped on
`vk_scheduler.h:871 ReserveRecordData: Assertion Failed`: a copy's region list goes into the 128 KiB recording
chunk with its command, and an upload of game-memory copies had more than ~5400 regions. Buffer copies,
buffer-to-image and image-to-buffer copies are now recorded as several commands of at most 96 KiB of regions.

## Staging rings; big uploads (2026-12-09)

- Each staging ring kept 512 MiB of blocks forever (`BB_STAGING_KEEP_MB`) and idle ones beyond for 3000 frames: on
  devices under 10 GB the keep is 64 MiB, and idle blocks go after 60 frames while memory is short.
- Character creation still staged two uploads of ~400 MiB at once (800 MiB of dedicated staging, the texel arena going
  from 64 to 876 MiB). Bounding it needs the GPU to finish part of an upload before the rest is staged, which cannot
  wait in the middle of a draw's bindings. `Big upload:` lines (uploads of 32 MiB or more: size, ranges, the binding's
  address, size, class, read/written) say which bindings they are.

## Huge texel bindings (2026-12-10)

The `Big upload:` lines named them: DS3 binds texel buffers of 672, 736 and 886 MiB over its 3 GiB graphics heap,
written by the shader, and copy mode staged each whole (896 MiB of staging at character creation).
- Never-written direct memory (no data in the runtime's memfd, no shared granule: `runtime_memory_phys_unwritten`)
  in uploads of 4 MiB or more is filled with zeros on the GPU instead of staged (2 MiB pieces; `BB_ZERO_FILL=0`: off).
  The memory line counts it ("zero-filled on the GPU").
- A storage descriptor larger than the device's range (128 MiB on Adreno) is undefined; DS3's showed as invisible
  class previews, missing faces and a "device lost" on entering the game. Descriptors are capped at the range
  (robust access: zeros past it, writes dropped) and logged (`Storage binding over the device's range:`). Reaching
  the rest needs paged access through copy mode's BDA page table, which the paged path (layer memory) does not
  support yet.
- (later) The capped descriptor reaches 128 MiB, but the buffer cache still made the whole binding resident and
  uploaded it: one compute shader (1550f894) binds written texel buffers of 134-1375 MiB, and the game-memory copies
  reached 1.2-1.4 GB. The range given to the buffer cache (sync, residency, write tracking, image invalidation) is
  now capped like the descriptor (the device range less 4 KiB for the alignment).

## Shedding earlier (2026-12-10)

After capping the bindings, game-memory copies fell to 384-721 MiB, but both runs still ended with 260-450 MB
available (212 MiB of the arena free slots in half-used chunks, 187 MiB of VRAM copies idle under the cap):
- arena repack while memory is short: from 32 MiB of free slots, up to 128 MiB a second (128 MiB / 32 MiB a second
  otherwise);
- VRAM copies: the cap is 0 while memory is critical (every copy idle for 2 s goes);
- the watcher's thresholds are settable (`BB_MEM_CRITICAL_MB`, `BB_MEM_TIGHT_MB`: 512 / 1024), 800 / 1400 on devices
  under 10 GB, checked every second while tight.
- Uploads outran the GPU while the first area streamed in (staging ring 432 MiB in 27 blocks plus 144 MiB of
  dedicated buffers; 279 MB available). While memory is short and more than `BB_STAGING_THROTTLE_MB` (192 on devices
  under 10 GB, 0: off) of staging is still in flight, a draw or dispatch first lets the GPU finish
  (`Rasterizer::Finish`, as a guest wait does), so the ring's blocks are reused instead of growing. Logged every 64th
  time (`Memory: uploads waited for the GPU`).
- (later) The throttle fired once and the ring still reached 26-27 blocks: uploads within one draw's setup pass no
  check, and the ring was trimmed only per frame (few while an area loads). It now looks at all the pool holds
  (`TotalBytes`), at most every 100 ms, and after the GPU finishes frees the ring blocks beyond the kept ones and the
  dedicated buffers at once (`TrimNow`).

## Paged access for oversized bindings (2026-12-10)

In game, armour pieces and the helmet floated away from the body: the skinning compute shader 1550f894 writes into
texel buffers that run from their base to the end of one of three pools (134-1375 MiB); capped at 128 MiB, writes
past the cap were dropped. With `BB_PAGED_OVERSIZE=1` (run-bionic.sh, copy mode) bindings over the device's storage
range go through copy mode's BDA page table, as layer memory's paged buffers do:
- the shader compiler pages buffers from `Shader::paged_buffer_min_size` (the device range + 1) and, with
  `Profile::paged_faults`, gives paged shaders the fault buffer; a paged access to a page with no table entry marks it
  (`paged_fault`, as DMA's get_bda_pointer does), and the fault manager makes it resident for the next use;
- the binding is a 32-byte record (`BufferCache::CopyPagedRecord`: guest address, size, trash address); written
  bindings mark the range's resident blocks GPU-modified;
- only the blocks a shader touches take memory (no whole-range residency or upload). The first write to a block
  that was not resident goes to the trash buffer: one frame late, once per block.
- The per-block VRAM copy table (`copy_fifo_seq`, 2^24 u32 for a 40-bit address space and 64 KiB blocks) was a
  std::vector filled with zeros at start: 64 MiB of RAM. It is a `LazyZeroArray` now (anonymous memory, pages commit
  when written). The save-load run with paged access ended with 814 MB available and Vulkan at 1.2 GB (2.1 GB the
  run before), killed without a fault line during the load.

## The game's copy of uploaded data to zram (2026-12-10)

Textures already stay compressed (the Adreno samples the PS4's BC formats). What exists twice is uploaded data: the
game's copy in its memory and the GPU's (~400 MB of vertex and texel duplicates, plus texture sources), while zram was
9 % used when Android stopped the game. After an upload (`UploadCopies`, the copy threads and the direct path), while
memory is short, the whole pages of the source go to zram (`MADV_PAGEOUT`, `bbport_pageout.h`, 64 KiB and up); the
game's next access decompresses them. Write tracking is mprotect-based on Android (`BB_UFFD=0`), which swapping keeps.
`BB_PAGEOUT=0`: off. The memory line counts it ("game copies of uploads sent to zram").
- (later) Only 146 MB went to zram in a run whose load added ~700 MB of Vulkan memory in seconds: texture snapshots
  (`ObtainSnapshot`, the copy threads' `RunGuestCopy`, BB_PREUPLOAD=0 on Android) never passed the hook, and upload
  ranges under 64 KiB were skipped. `RunGuestCopy` pages out too, from 16 KiB.

## Texture quality "eighth" (2026-12-10)

With 395 MB of uploads' game copies in zram, the next run stayed in game longer and was stopped with 794 MB available
(memory stalls): what remains is mostly unswappable GPU memory (textures 369 MB in 840, game-memory copies 784 MB).
Quarter quality skips at most two levels and stops at 512 texels (a 1024 texture loses one, a 512 one none). `eighth`
(settings: "Eighth (8 GB devices)", `BB_TEXTURE_QUALITY=eighth`) skips up to three, down to 256 texels.

## Paged fault-ins as GPU data; zram for cold data only (2026-12-10)

- The armour stayed in one place, flickering: a page brought in by a fault was not marked GPU-modified until the
  next bind of the skinning shader, so draws could read the range in place from the game's memory (unified memory)
  rather than the GPU's copy. Pages faulted in within a range a paged binding writes (`paged_written`) are marked at
  once (`BufferCache::OnPagedFault`), and a line every 5 s counts the fault-ins.
- 2.2 GB went to zram while only ~250 MB stayed out (stalls, 14 FPS): uploads of data the game rewrites each frame
  were paged out every time. A 64 KiB block paged out in the last 30 s and uploaded again stays in RAM
  (`BbPageout::PagedAt`, a lazily committed table; the memory line counts what was left).
- `onTrimMemory()` reaches the app's process, not the game's (run-bionic.sh starts it as a native process); the
  watcher already follows MemAvailable and PSI every second there.
- (later) The armour still stayed behind and no fault-in was ever logged: a program's `uses_paged_buffers` came from
  its first permutation, while copy mode pages by the sharp's size, which changes between dispatches of the skinning
  shader. A program compiled first without an oversized buffer had no fault marking in its later paged permutations,
  and the rasterizer never scheduled the fault scan. In copy mode every program with guest buffers is now compiled
  as possibly paged, the fault scan is scheduled where a paged binding is bound, and ShaderBinaryVersion is 12 (the
  shader cache is rebuilt). The fault-in line also logs its first call.

## Copy-back of idle GPU-data copies (2026-12-10)

Paging works (5606 blocks faulted in, 5447 in the skinning write range) but added ~350 MiB of game-memory copies; the
FIFO kept 160-320 MiB of idle copies because they held data only the GPU has (`CopyHasGpuData`). While memory is
critical, an idle copy (2 s, not bound in the last two submissions) with GPU data is copied back into the game's memory
(`DownloadMemory`, then the tracker's GPU marks when nothing is left), returned like the others, and its pages go to zram.
32 MiB a second. The FIFO line counts what was copied back.
- (later) SIGSEGV at address 0 in `Scheduler::PopPendingOperations`: the copy-back ran from inside the fault manager's
  deferred operation (ObtainBuffer -> the FIFO drain -> DownloadMemory -> a scheduler wait), and the wait ran the
  deferred operations again under the running one (the queue's mutex is recursive). The copy-back is skipped while a
  deferred operation runs on the thread (`Scheduler::InPendingOperation`); a later drain does it.

## Paged writes: blocks bound again before the write, and fault diagnostics

With `BB_PAGED_OVERSIZE=1`, a write into a block that has no copy goes to the trash page, and the fault brings
the block in for the next use. The armour stayed detached even with the faults handled: in a 3-minute run, faults
brought in about 20,000 blocks (1.2 GB), but the arena did not grow. So the skinning blocks keep faulting again,
and each time that frame's skinned vertices are lost.

- Before a paged write binding is recorded, blocks of its range that faulted in before and have no copy now are
  bound again (ObtainBuffer). This happens at most once per submission, and 512 blocks at a time.
- Before a fault's ObtainBuffer, `PagedFaultPrepare` counts first and repeated faults per block. If the block
  already has a copy (its page table entry was 0 anyway), the entry is written again.
- The 5-second fault line now gives different blocks, blocks faulted again, faults on blocks that already had a
  copy, entries filled again, and blocks bound again before a write. It also lists the paged write ranges.

## The page table descriptor was over the device's storage range

The BDA page table is 512 MiB: one entry for every 16 KiB block of the 40-bit space. Shaders bound it as one
storage descriptor of that size, but Adreno's maxStorageBufferRange is 128 MiB. On Turnip, every entry then read
as 0. The diagnostics in 812f5c1 showed the effect: only 53 different blocks faulted, but they faulted 7,700
times, and 99.8% of those faults were on blocks that already had a copy. Refilling the entries did not stop the
faults. Every paged write went to the trash page, so the skinned armour was never written.

The table is now bound as its first `min(size, maxStorageBufferRange)` bytes. 128 MiB of entries covers guest
addresses up to 256 GiB, and DS3's pools are at about 70 GiB.

## Paged writes mark only the blocks they reached

`CopyPagedRecord` used to mark every resident block of a written paged binding's range as GPU data on each
bind. DS3's merged range is 939 MiB of its vertex pool. In the first run with working paging, this happened:

- 600+ MiB of idle copies could not be returned while memory was critical; they were tagged as GPU data, so only
  copy-back could free them, at 32 MiB a second.
- About 20,000 vertex bindings per memory line were refused unified memory as "over GPU data". They took copies
  instead, holding 300 MiB of the world's vertices twice.

Now only blocks that a paged access faulted in are marked; there are a few dozen. They are kept in a sorted list
(`paged_seen_list`), which the bind-before-write prefetch also walks. A block made resident another way and
written without a fault stays unmarked; skinning writes it again every frame before the draw reads it.

## Memory: copies by reason, smaller VMA blocks, one device-local staging block

- `Memory copies by why not shared`: arena blocks that duplicate game memory, grouped by why their binding was
  refused unified memory. The groups are written (within one granule or over one), crossing a granule (a binding
  no larger than one granule, or larger), over GPU data, CPU-rewritten, class off, and other. `BbUma::last_refusal`
  is set per thread in UmaDirect and kept in bits 4-6 of `arena_class_table`. These numbers decide whether shared
  memory needs multi-granule dma-bufs. A pair of granules cannot be sparse-bound on the Thor (it hard-reset the
  phone), so a binding over two granules needs one dma-buf for both, and `runtime_memory.c` assumes one fd per
  granule. GPU writes into shared memory depend on the same change, since DS3's written texel bindings are 60-125
  MiB.
- Devices under 10 GB: `BB_VMA_BLOCK_MB=32` (was 64). There was about 130 MB of slack in VMA blocks while
  exploring.
- The device-local staging ring (texture detiling scratch, "unnamed DeviceLocal" 16 MiB blocks) keeps one block
  while memory is short, instead of `BB_STAGING_KEEP_MB`'s worth. It held 88-248 MiB.

## Lean staging at all times on small-RAM devices (BB_STAGING_LEAN)

At DS3's save load, staging reached 660 MiB of VMA buffers while 1.5 GB was still free: 248 MiB of device-local
detiling blocks, 192 MiB of upload blocks and 156 MiB of dedicated buffers. No staging limit applied yet, because
they only applied once memory counted as short. Memory then went critical, and Android stopped the game in the
middle of the load. With `BB_STAGING_LEAN=1`, the staging trims and the throttle act as if memory were always short:
- ring blocks idle for 60 frames go
- the device-local ring keeps one block
- dedicated buffers of 64 MiB and up go as soon as the GPU is done with them
- draws wait for the GPU when staging passes `BB_STAGING_THROTTLE_MB`

run-bionic.sh sets it on devices under 10 GB.

## Texture collector without the arena; throttle keeps one submission running

- The texture collector's usage no longer counts the arena's copies of game memory (`residency_alloc_bytes`); the
  buffer cache returns those itself. While exploring, the usage stayed at 1.5-1.9 GB against a 1 GB budget with
  only 320-360 MB of images. Every texture unused for a second was evicted and uploaded again: hundreds per 10 s.
- The upload throttle flushes and waits for the submissions before the newest one, so the newest keeps running.
  Before, `Finish` idled the GPU: 769 waits in a few minutes of exploring, with the frame rate falling to 13. With
  `BB_STAGING_LEAN` alone (memory not short), the limit is twice `BB_STAGING_THROTTLE_MB`.

In-game, copies duplicating game memory by reason (first area, a few minutes of exploring): crossing a granule
260-280 MB (small bindings) + 60-85 MB (larger ones), written over a granule 145-257 MB, CPU-rewritten 22-120 MB,
written within a granule 22 MB. Multi-granule shared memory would address about 350 MB of crossing copies, and
with GPU writes into shared memory, up to another 250 MB.

## No sparse promotions while memory is short

A promotion copies the whole granule into its dma-buf. Holes the game never wrote are filled with zeros, so the
whole 8 MB is committed in memory that cannot be swapped; a copy commits only the blocks bound. During DS3's save
load the shared granules went from 16 to 64 in a few seconds (up to 384 MB), and Android stopped the game at 719 MB
available. Two runs in a row ended this way.
- Memory critical: no promotion.
- Memory short: only granules whose memfd holds data for at least half of them (`runtime_memory_phys_data_bytes`,
  SEEK_DATA/SEEK_HOLE).
- A refused granule is asked again after 5 s (`uma_failed_granules`).

## Hoisted copies in pieces

`RecordHoistedData` (a buffer copy moved in front of a render pass) took the whole region list into a 128 KiB
prepass chunk and stopped DS3 after a long session ("RecordHoistedData: Assertion Failed"). It is now recorded in
pieces of 96 KiB of regions, as `RecordInPieces` does.

## Granule runs: shared memory across granules (BB_UMA_RUN_MB)

A binding that crosses an 8 MB granule could not be shared: one GPU buffer is bound to one VkDeviceMemory, and
each granule was its own dma-buf. The Thor hard-reset when granule memory was sparse-bound. In-game that left
330-360 MB of copies. Now a run of granules is promoted together as one dma-buf (one Chunk spanning them, one
buffer):

- Runtime: `granule_base[g]` is the run's first granule, and a granule's bytes are at `uma_off(g)` in the run's
  fd. Every mapping of a shared granule uses that offset: `map_uma`, compaction, and its backing remap.
  `promote_range(g, n)` is the old `promote_granule`, over n granules under one freeze; `promote_granule(g)` is
  `promote_range(g, 1)`. `demote_granule` demotes the whole run its granule is in.
  `runtime_memory_promote_run(phys, size)` holds at most 64 granules. `UMA_MAX_ALIASES` is 32 (was 16).
- GPU: `UmaDirect` uses the chunk at `phys` (a granule or a run) as the shared memory a binding needs. If a binding
  crosses it and no granule of the range is shared yet, it asks for the run (`UmaPromoteRun`), up to
  `BB_UMA_RUN_MB` (64; bbport.ini `uma_run_mb`; 0 turns runs off). Arming and `UmaUse` go by the chunk's start and
  size. The demoter looks at a run once, from its first granule. It is released when none of it is allocated, and
  its dynamic share counts all its blocks.
- Not yet: GPU-written bindings are still refused (written over a granule: 145-257 MB in-game).

## Save load: lean rules from the start on small-RAM devices

Two runs in a row of 404807f were stopped by Android during the save load, at 420-950 MB available. Their memory
lines match the 039baf5 run that got through: the load sits on the edge. The game's memory reaches about 2 GB and
Vulkan about 850 MB before the watcher counts memory as short. With `BB_STAGING_LEAN` (devices under 10 GB), two
more rules now apply from the start instead of only once memory is short:
- The game's copies of uploaded data go to zram (`BbPageout::AfterUpload`; the hot filter still keeps data uploaded
  again within 30 s).
- Granules or runs whose memfd holds data for less than half of them are not promoted. Promoting commits the whole
  range in memory that cannot be swapped.

## Copy-back while short, in runs; granules demoted to join a run

- Idle GPU-data copies are copied back whenever memory is short, at 16 MiB a second (64 when critical). Before,
  this only happened at critical, one 16 KiB block per DownloadMemory, and 2 MiB came back in a whole session
  while 430 MB of idle copies stayed. Candidates are collected during the FIFO walk and downloaded in runs of
  blocks (one readback per run, within an arena page). Blocks whose data all came back are returned and their game
  copy paged out; the others go to the back of the queue.
- A binding across granules where some granule in the range is already shared alone could not form a run (270
  MB of crossing copies stayed in-game). UmaDirect now records the wanted run (`uma_join_wanted`, at most 32). The
  demoter (step 1b) demotes the shared chunks lying wholly inside it, up to 4 granules per pass, once the GPU is
  past them. It skips this while memory is critical, and for a mostly never-written run on small-RAM devices.
  These demotions do not start the wait before a promotion, so the next binding across them shares the run.
  Logged as "shared granules demoted to join a run".

## Dense promotions at critical; throttle every 20 ms at critical; zram page-out does not take

- At critical, granules at least 3/4 written are promoted again (before, no promotion at all at critical). Promoting
  a dense granule frees its memfd pages, so it costs little and avoids the copies. With every promotion refused at
  critical, a session sat at 500 MB available with 64+ promotions put off.
- The upload throttle checks every 20 ms at critical (100 ms otherwise). The device-local detiling ring reached
  200 MiB at 500 MB free.
- Measured: `BbPageout::AfterUpload` reports bytes asked for, but the process's shmem did not fall
  (ce351e3: "sent to zram 432 MB", swapped 0 MB, shmem 1558 MB). MADV_PAGEOUT skips pages mapped more than once,
  and every page of guest direct memory is mapped twice: at its guest address and in `backing_base`, the runtime's
  view of the pool. The one run where shmem fell (to 930 MB) was Android compacting the whole process. Reclaim by
  the kernel itself (kswapd) can still swap these pages.
