# lizard: an LZ5 2.0 decoder for the PC/Linux builder

`lz5unoodle` answers the same decode protocol as [../ooz](../ooz/README.md)'s `unoodle`, but with the
open-source **LZ5 v2.0** decoder instead of Oodle. DRAGON QUEST XI S's legacy Unreal paks use compression
method 3 — LZ5 2.0 (`LZ5_versionNumber` 20001, level byte `0x2d` = LIZv1 + Huffman) — which ooz cannot
decode. The game's own `LZ5_decompress_safe` is ARM64 code and the Mac host that served it is not
available on a Linux developer machine; this worker removes that dependency for shader preparation.
The phone does **not** need it: there, `OodleService` runs the game's own decoder natively.

## Provenance and licence

The decoder files are an unmodified, decoder-only subset of
[inikep/lizard](https://github.com/inikep/lizard) tag `v2.0`
(`6d3d5d53c8eb39372912b91d935ac4bcc63ac679`, the release that was still named LZ5 v2.0), all under the
**BSD 2-Clause** licence in [LICENSE](LICENSE). `sha256.tsv` records every copied file's hash; `build.sh`
checks them before compiling and refuses a changed vendored file.

| Upstream file | Why |
| --- | --- |
| `lz5_decompress.c`, `lz5_decompress.h`, `lz5_common.h`, `lz5_compress.h`, `lz5_decompress_lz4.h`, `lz5_decompress_lz5v2.h` | the block decoder (both LZ4-codeword and LIZv1-codeword levels) |
| `entropy/{bitstream.h,entropy_common.c,error_private.h,error_public.h,fse.h,fse_decompress.c,huf.h,huf_decompress.c,mem.h}` | Huff0/FSE literal decoding (the `0x2d` level) |

`lz5unoodle.c`, `build.sh` and this note are this project's own code (MIT), not upstream Lizard code.
Compressors, frame tools and the upstream CLI are **not** copied: only `LZ5_decompress_safe` is needed.
No binary is committed here; `build.sh` builds one on the machine that prepares a pack.

## Build and protocol

```
dm/third_party/lizard/build.sh <work>/tools/lz5unoodle [compiler ...]
```

The worker reads `<u64 compressed length><u64 raw length><compressed bytes>` from stdin and writes
`<u64 decoded length>[<decoded bytes>]` to stdout, one stream at a time, with a `0` answer when the
stream is refused (`shader_split.py` `oodle_ask`, `DM_LZ5_DECODER`). Sizes are capped at 1 GiB and at
`INT_MAX`, and a refused stream is reported on stderr. The decoder is the upstream one, checked against
its own bounds; no game bytes or paths are stored in this folder.

## Version bump

To update the decoder, replace the pinned files together, re-run `sha256.tsv` from the new upstream tag,
and change the pin and licence note above in the same change. The build is checked by
`dm/tools/tests/test_lz5unoodle.py`, which builds the worker and exercises the protocol and its
fail-closed paths against a hand-written LZ5 block (no game data).
