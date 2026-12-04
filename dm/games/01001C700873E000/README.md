# GOD EATER 3 (`01001C700873E000`)

Base version 2.5.1 (`v0`, NCM v720896), BANDAI NAMCO Entertainment, Nintendo SDK 6.4.2, NVN and CRIWARE. The host loads `main`, `subsdk0` (NintendoSDK_movie) and `sdk`. Engine not separately verified.

Profile made from a survey of a `.nup` read in place (no unpacking/extraction). Android reaches gameplay on Mali-G77 with PanVK. Missing scene geometry is still open.

## Identity

- Title ID / program ID `01001C700873E000` (NACP and NPDM `ACI0`), one `base` package, no updates or add-ons.
- NACP title `GOD EATER™ 3`, version `2.5.1`, publisher `BANDAI NAMCO Entertainment Inc.`.
- `main` 21.7 MB + 96.3 MB bss, `subsdk0` 3.6 MB, `sdk` 5.2 MB, `rtld` 7.4 KB; `nvnBootstrapLoader` in `main` and `sdk` (NVN); CRIWARE strings in `main`.
- `build v0 2.5.1` keyed by NSO build ID: `main=c0f144f5139f542ef1aedc8cdfe34251`, `subsdk0=16577266bb9797abf6029f85025f6d35`, `sdk=184751379007f9c50fc96ba4d26a5dca`.

## Memory

- NPDM declares **0 MB of system resource** (`sys_resource 0x0`, `IsVirtualAddressMemoryEnabled` false).
- `main` sets its own heap of at most pool − 64 MB − 96 MB of bss (96 MB `main` bss counted as used); no profile key from a boot yet.
- Initial keys from `dm/games/profile_guess.py` (provisional, refine on a real boot): `mem_reserve 0x100000000`, `mem_alias 0x10000000`, `mem_stack 0x10000000`, `app_pool 0xCD500000`, `sys_resource 0x0`.

## Files and shaders

- RomFS: 43 files, 15.17 GB; `romfs_marker resource/common/boot_config.ini`.
- `resource/target/nx/pack/mount/retail/archive*.pk` / `.pkh` / `.pfs` (CRI packs, `archive_patch10` overlay), CRI USM `.usm` videos under `resource/target/nx/video`, `config.ini` / `boot_config.ini`.
- The shader map has 5,547 keys from BNSH in `main` and KPKy entries in the RomFS `.pk` archives. The archived Android library with input stamp `6da7603dcfea` has 3,965 entries. Its index includes no `vs_other.bin` or `ps_other.bin` keys.
- The game log reports missing vertex shaders from `archive00.pk` around the point where character and scene geometry fails to appear. Examples include `633104cc8253e01b` and `e271caa96c9855b7`. The host queued runtime shader requests. [Shader layers during play](../../../android/SHADERS.md#shaders-the-library-lacks) can now build those requests with a prepared Switch 1 library. Rendering with the resulting layer still needs a phone run.

## Found on this game

No recorded findings yet.
