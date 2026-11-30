# Ys X: Nordics (`0100BAC01E57E000`)

Base game 1.0.3 (NCM version `v196608`, no update in the supplied package), SDK 17, publisher NIS America. Rendering is through NVN (`main` imports `nvnBootstrapLoader`; 21 GLSLC outputs are embedded in `main`).

**Status (current): provisional profile, bring-up open.** Nothing has been run on a phone yet. The profile was made straight from the `.nup` (nothing unpacked) with `dm/games/profile_guess.py`; its memory keys are guessed by rule, not measured.

## What was found

- **Modules.** `main` `c55f6b8a…`, `sdk` `71b1a025…`, plus `subsdk0` (`NintendoSDK_movie`, build `29b829cc…`) and `rtld`. The profile rewrites `main` and `sdk`; the host supplies `subsdk0`'s imports.
- **NPDM.** Declares 16 MB of system resource, and `main` sets a heap, so the profile uses the large `mem_reserve` / `mem_alias` split (guessed, not measured).
- **RomFS.** Folders `ai`, `asset`, `bgm`, `dialogue`, `movie`, `scene`, `script_*`, `se`, `system`, `table_*`, `ui_*`, `vfx`; `shader_list.txt` and `ui_shader_list.txt` name the shaders.
- **Shader tables.** Produced by `dm/gfx/tools/shader_split.py` reading the RomFS inside the `.nup`; `shader_groups` is a first guess (`/vfx/`, `/ui_`, rest).

## Open

- Memory keys, shader groups and the rest of the bring-up are unverified; see [03-bringup.md](../../../docs/agents/03-bringup.md).
