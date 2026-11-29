# Outlast: Bundle of Terror (`01008D4007A1E000`)

Base game 1.0.1 (NCM version `v65536`), SDK 4.4.1, NVN, Red Barrels' Unreal Engine 3 (package version `0x364` = 864) with Wwise. The profile was made from a survey of the user's own `.nup` (read in place, no extraction). On Android (Turnip on Adreno 650) the game now boots to its frame loop at 30 fps with audio and a picture; the remaining faults below are marked open.

## What the dump holds

- One `base` package with ExeFS and RomFS. The `.nup` carries the game's meta block (title `Outlast`, publisher Red Barrels, version 1.0.1). The ExeFS has no `control.nacp`, so the display version comes from the meta block.
- Modules `main` (`c3d46bb3c7059db1b2127371f6603ddd`), `subsdk0` (NintendoSDK_movie, `d367871ea581edfb44fe7f9b934487de`), `sdk` (`9f834fc45b7849a9472b28f7167698f1`) and `rtld`. `main` imports from `subsdk0`, so the movie module is kept; `rtld` is replaced by the host.
- The NPDM declares 16 MB of system resource (virtual address memory) and `main` sets a heap. `game.tsv` uses the usual 5 GB block with a 4.375 GB alias region; these are survey values, not measured.
- RomFS: 726 files, about 5.69 GB, under `OLGame/CookedSwitch` (352 files) and `OLGame/CookedSwitchDLC` (353 files), plus 13 Sofdec `.mp4` movies under `OLGame/Movies`. The cooked packages are UE3 `.xxx` files (332) with a `.tfc` texture cache; Wwise `.bnk` files carry the audio.
- Four PhysX NROs (`PhysXCooking`, `PhysXCore`, `PhysXExtensions`, `PhysXLoader`) are registered by `.nrr` files at the RomFS root. They import nothing outside `main subsdk0 sdk`, so no extra module is needed; the NRO collector takes the four.

## Files and shaders

- The engine's shaders are in two copies of `GlobalShaderCache-Switch.bin` (`OLGame/CookedSwitch` and `OLGame/CookedSwitchDLC`, 2,306,301 bytes each, magic `BMSG`) and in the cooked UE3 packages. Each cache holds 1,705 code areas (`78563412`) and 1,705 control sections (`34127698`), with a **variable** control length around 0x150–0x260 bytes. At runtime the game builds a **0x848-byte** control section from those records (measured with `DM_NVN_SHDUMP`), not the 0x880 of later SDKs.
- `shader_split.py`'s `ue3_shaders` reader was written for SDK 14 / Batman: Arkham Knight's fixed 0x880-byte control section with its code length at `+0x704`. On this SDK 4 cache it finds no shaders, and the `.xxx` packages hold Oodle-compressed chunks that cannot be decoded on this Linux builder. A static split is still open.
- **Current: 728 shaders** in `shader_map.tsv`, translated into the library with `dm/gfx/tools/shader_layer.py --build` (728 shaders, 820 modules, all valid for `spirv-val --target-env vulkan1.3`). Part came from `DM_NVN_SHDUMP` at draws, the rest from `DM_NVN_SHDUMP_ALL` at program binds: with that switch a phone run of 25–90 s with no player input collected 518–707 shaders, because the game binds its programs before the scenes that draw them. A code area handed over at bind may live in the host's UE3 allocator, so the dump reads it through the Android replay (`vka_read`) before falling back to guest memory. This is still a player-run set, not a complete library: of the 1,705 records in `GlobalShaderCache-Switch.bin`, only 47 could be matched back by the 24-byte field at control `+0x7d0`, and the rest of the cache needs a reader that reproduces the game's runtime expansion of its compact record.
- `shader_groups`: `/OLGame/=olgame /.nrr/=nrr`. `romfs_marker` is the small `OLGame/CookedSwitch/PluginInfo.xml`.
- No GLSLC compiler outputs, no loose BNSH/BAHS in the RomFS, no SPIR-V files.

## Found on this game

- **Resolved: UE3's allocator reserved address space the guest could not give it.** `GMalloc`'s setup (`main+0xb6f920`) allocates an 8-byte object and writes the guest's 25-slot UE3 vtable into it; its binned allocator reserves large regions at startup. The cut in `patches.py` skips that store and an observation gate puts the host allocator's vtable in the object (`hle_uemalloc.c`, build `c3d46bb3…`). Outlast's dispatchers call Malloc / Realloc / Free / QuantizeSize at vptr `+0x10` / `+0x18` / `+0x20` / `+0x28`, unlike Batman's `+0x20` / `+0x28` / `+0x30` / `+0x18`.
- **Open: a null render object at the first frame.** A render object stored at `+0x7160` is null when the first lit scene is set up; `nvnBufferGetAddress` receives `NULL+0x10` and the game dereferences the object. The cuts in `patches.py` and the guard in `hle_nvn.c` skip it so the game reaches its frame loop; the cause was not found.
- **Open: SDK 4 alignment assert.** `sdk+0x81d14` traps on a misaligned pointer while NROs load. The caller already handles a null return, so the cut turns the trap into `ret`; what makes the pointer misaligned was not found.
- **Open: pools and command memory with no storage.** The game hands `nvnMemoryPoolInitialize` a non-virtual pool with `mem=NULL` and later calls `nvnCommandBufferAddCommandMemory` with a null pool. `hle_nvn.c` lends anonymous storage to such pools and recycles host-lent command segments older than 120 frames; the cause of the missing storage was not found (compare [Model heaps sized by the host's command record sizes](../../../docs/reference/memory.md#model-heaps-sized-by-the-hosts-command-record-sizes)).
- **Open: input in the mail/document scene.** Buttons work in the main menu but not on the email viewer where the game prompts `B Back`; which `nn::hid` state that scene reads was not traced.

## Open

- No static shader reader or full library: the current map is the set of shaders a player happened to reach. The variable-length UE3 records need a reader before `dmsh_build.py` can make a complete library on Linux.
- `shader_facts.tsv` and `shader_pairs.tsv` are still empty: the requests carry no vertex/pixel pair information, so vertex outputs are not padded for their pixel shaders.
- The workarounds above are stopgaps, not root-cause fixes; each is marked open in its code comment.
- SDK 4 differs from the SDK 16 sizes the host was converted to: NVN object sizes, service layouts and API version need checking one by one ([nvn-objects](../../../docs/reference/nvn-objects.md)).
- `depth_mode` is unset; set it to `zero` only if disassembly shows `nvnDeviceSetDepthMode` with near = 0.
- The memory layout, `romfs_marker` and module set are survey values, not measured.
