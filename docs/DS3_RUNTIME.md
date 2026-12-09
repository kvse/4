<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
# Dark Souls III runtime (ds3 branch)

This fork of Bloodborne-Android (by ducvd89) is being turned into a dedicated Dark Souls III port. It is a modified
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

## Next

1. Boot DS3 with the runtime and log the unresolved imports it hits first (`unresolved` in `src/probe.c`).
2. Implement the missing imports in the order DS3 reaches them: libkernel and libScePosix first.
3. Frontend: accept CUSA07439 01.03, new package name and branding.
