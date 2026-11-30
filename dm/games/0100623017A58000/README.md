# Alan Wake Remastered (`0100623017A58000`)

Base game 1.0.1 (the NACP display version; NCM version 65536), SDK 13.3.0, NVN, Remedy's engine (RFX shader archives and `.rmdp` data packages) with Havok and FMOD. The dump is one base package, no updates and no add-ons: three code modules (`main`, `rtld`, `sdk`) and a RomFS of 405 files, 15.52 GB — `.rmdp` packages with the game data and videos, 75 compiled `.shaderbin` files, Wwise-style sound banks and XML configuration. The profile and the shader tables were made from the user's own `.nup`, read in place; **bring-up is still open** — no Mac, iPhone or Android run has been made.

## What it needs

| Setting | Where | Why |
|---|---|---|
| `modules main sdk` | [`game.tsv`](game.tsv) | `main` imports only from `sdk`; there is no `subsdk` on this build |
| `romfs_marker shaders/build/switch` | `game.tsv` | the directory that holds the RFX shader archives, present in every copy of the game |
| `build v65536 1.0.1 main=6520258d00aea915839f16acdcf00682 sdk=2bf3519216f5b9d3e8ce26863c2e98b6` | `game.tsv` | the build IDs read from the two NSOs in the `.nup`'s ExeFS; fixed addresses must never run on another build |
| `mem_reserve`, `mem_alias`, `mem_stack`, `app_pool`, `sys_resource` | `game.tsv` | the survey's provisional partition: the NPDM declares no system resource, so `main` sets a heap of at most the pool − 64 MB and the 3.25 GB heap region holds it; refine after a real boot |
| `shader_groups /shaders/=shaders` | `game.tsv` | all shader archives are under `shaders/build/switch/` |
| `shader_note Alan Wake Remastered shaders` | `game.tsv` | the shader map's source description |

SDK 13.3.0 is older than Mario's SDK 16: NVN object sizes, API versions and service layouts differ, so any boot failure must be checked against [NVN objects](../../../docs/reference/nvn-objects.md) rather than assumed to be the game's own code. The partition keys are guesses from the files, not measurements: [memory](../../../docs/reference/memory.md) explains why they need a boot before they are trusted.

## Shaders

The 75 files under `shaders/build/switch/` are Remedy **RFX** archives (`RFX ` magic, a name, a list of included HLSL headers and their hashes, then the compiled programs). Each program is an NVN graphics code area ending at its 0x880-byte control section, with the code length at control `+0x704`. Vertex and pixel programs alternate: `StandardMaterial.shaderbin` alone holds 5,016 pairs, `Taken.shaderbin` 7,272. This needed a new general reader in `shader_split.py` ([shaders.md](../../../docs/reference/shaders.md#remedy-rfx-shader-archives)), with `test_rfx.py` covering both stages, rejected lengths and the file dispatch without game data.

The full split reads **2,265 distinct shaders** (603 vertex, 1,658 pixel and 4 compute; the archives hold tens of thousands of programs, many byte-identical) and **3,797 variation pairs**, with no `[RED]` lines. It also writes four compute-shader answers (`local` / `shared`). No Vulkan shader library has been built from this package yet; whether the translator accepts every program is still open.

## Survey

Nothing was extracted from the `.nup`: `dm/tools/nup.py` listed its packages, `nup_meta.py --show` read the title, publisher and version, `profile_guess.py` read the ExeFS modules and RomFS through `.nup:base/...` paths, and `nacp.py` read the control data the same way. `shader_split.py` then split the shaders straight from those paths into `<game folder>/0100623017A58000-work/android-shaders/pkg.tmp/`. No game file was copied into the repository. The rewrite-site census and the imports-vs-hooks report have not been run, since `build_ipa_from_nsp.py --survey-only` takes a folder dump and no sparse stand-in was made for this game.

## Found on this game

- **Remedy RFX shader archives**: first game with this container; the reader in `shader_split.py` is general ([shaders.md](../../../docs/reference/shaders.md#remedy-rfx-shader-archives)).

## Status

Profile, shader tables and docs are in place; the new reader's unit tests and the Python doc tests pass. There is no `readiness.tsv` and no `nxGames` row yet: nothing has been tested on a phone, and the game is not claimed as supported on Android. A Vulkan shader library, an APK, bring-up on the Mac and a phone run on the system driver and a Turnip driver are still open, as in [03-bringup](../../../docs/agents/03-bringup.md) and [06-dev-loop](../../../docs/agents/06-dev-loop.md#checking-a-change-for-android).
