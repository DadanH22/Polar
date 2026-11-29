# Outlast: Bundle of Terror (`01008D4007A1E000`)

Base game 1.0.1 (NCM version `v65536`), SDK 4.4.1, NVN, Red Barrels' Unreal Engine 3 (package version `0x364` = 864) with Wwise. The profile was made from a survey of the user's own `.nup` (read in place, no extraction). Bring-up on Android is still open: nothing below has been validated on a phone.

## What the dump holds

- One `base` package with ExeFS and RomFS. The `.nup` carries the game's meta block (title `Outlast`, publisher Red Barrels, version 1.0.1). The ExeFS has no `control.nacp`, so the display version comes from the meta block.
- Modules `main` (`c3d46bb3c7059db1b2127371f6603ddd`), `subsdk0` (NintendoSDK_movie, `d367871ea581edfb44fe7f9b934487de`), `sdk` (`9f834fc45b7849a9472b28f7167698f1`) and `rtld`. `main` imports from `subsdk0`, so the movie module is kept; `rtld` is replaced by the host.
- The NPDM declares 16 MB of system resource (virtual address memory) and `main` sets a heap. `game.tsv` uses the usual 5 GB block with a 4.375 GB alias region; these are survey values, not measured.
- RomFS: 726 files, about 5.69 GB, under `OLGame/CookedSwitch` (352 files) and `OLGame/CookedSwitchDLC` (353 files), plus 13 Sofdec `.mp4` movies under `OLGame/Movies`. The cooked packages are UE3 `.xxx` files (332) with a `.tfc` texture cache; Wwise `.bnk` files carry the audio.
- Four PhysX NROs (`PhysXCooking`, `PhysXCore`, `PhysXExtensions`, `PhysXLoader`) are registered by `.nrr` files at the RomFS root. They import nothing outside `main subsdk0 sdk`, so no extra module is needed; the NRO collector takes the four.

## Files and shaders

- The engine's shaders are in two copies of `GlobalShaderCache-Switch.bin` (`OLGame/CookedSwitch` and `OLGame/CookedSwitchDLC`, 2,306,301 bytes each, magic `BMSG`) and in the cooked UE3 packages. Each cache holds 1,705 code areas (`78563412`) and 1,705 control sections (`34127698`), with a **variable** control length around 0x150–0x260 bytes.
- `shader_split.py`'s `ue3_shaders` reader was written for SDK 14 / Batman: Arkham Knight's fixed 0x880-byte control section with its code length at `+0x704`. On this SDK 4 cache it finds no shaders, and the `.xxx` packages hold Oodle-compressed chunks that cannot be decoded on this Linux builder. `shader_map.tsv`, `shader_facts.tsv` and `shader_pairs.tsv` are therefore empty.
- `shader_groups`: `/OLGame/=olgame /.nrr/=nrr`. `romfs_marker` is the small `OLGame/CookedSwitch/PluginInfo.xml`.
- No GLSLC compiler outputs, no loose BNSH/BAHS in the RomFS, no SPIR-V files.

## Open

- No phone run: the memory layout, `romfs_marker`, module set and shader coverage are survey values, not measured.
- The variable-length UE3 shader records need a reader before a shader library can be built on Linux; until then the game can only be brought up with shaders captured at boot.
- The UE3 engine's allocator may need the same host zone Batman's engine uses (`hle_uemalloc.c`); no disassembly has confirmed it.
- SDK 4 differs from the SDK 16 sizes the host was converted to: NVN object sizes, service layouts and API version need checking one by one ([nvn-objects](../../../docs/reference/nvn-objects.md)).
- `depth_mode` is unset; set it to `zero` only if disassembly shows `nvnDeviceSetDepthMode` with near = 0.
- Frame rate, rendering, input and audio are unknown until the game boots.
