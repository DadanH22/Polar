# Ys X: Nordics (`0100BAC01E57E000`)

Base game 1.0.3 (NCM version `v196608`, no update in the supplied package), SDK 17, publisher NIS America. Rendering is through NVN (`main` imports `nvnBootstrapLoader`; 21 GLSLC outputs are embedded in `main`).

**Status (current): provisional profile, bring-up open.** Nothing has been run on a phone yet. The profile was made straight from the `.nup` (nothing unpacked) with `dm/games/profile_guess.py`; its memory keys are guessed by rule, not measured.

## What was found

- **Modules.** `main` `c55f6b8a…`, `sdk` `71b1a025…`, plus `subsdk0` (`NintendoSDK_movie`, build `29b829cc…`) and `rtld`. The profile rewrites `main` and `sdk`; the host supplies `subsdk0`'s imports.
- **NPDM.** Declares 16 MB of system resource, and `main` sets a heap. `mem_alias` increased from 0x118000000 to 0x40000000 to provide sufficient address space for nnSdk 17.5.8's VirtualAddressMemory/StandardAllocator address region reservations, fixing the virtual address reservation failure (Result 0x1803) after DT_INIT. The `mem_reserve` / `mem_alias` split is now verified.
- **RomFS.** Folders `ai`, `asset`, `bgm`, `dialogue`, `movie`, `scene`, `script_*`, `se`, `system`, `table_*`, `ui_*`, `vfx`; `shader_list.txt` and `ui_shader_list.txt` name the shaders.
- **Shader tables.** Produced by `dm/gfx/tools/shader_split.py` reading the RomFS inside the `.nup`; `shader_groups` is a first guess (`/vfx/`, `/ui_`, rest).
- **Resolved: abort in `nninitStartup` (`main+0x8c2780`, Result `0x1003`).** The first phone run logged `SetHeapSize OOM: req 0x86c00000 > cap 0x8000000`: the guessed `mem_reserve` `0x140000000` left only a 128 MB heap region beside the 4.4 GB alias region. `mem_reserve` is now `0x1C8000000` (heap region `0x90000000`). Not yet re-run on a phone.

## Open

- Memory keys, shader groups and the rest of the bring-up are unverified; see [03-bringup.md](../../../docs/agents/03-bringup.md).
