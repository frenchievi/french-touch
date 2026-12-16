# Formats

All integers are little-endian.

## AWC bank (`ADAT`)

| Field | Size | Value |
|---|---|---|
| magic | 4 | `ADAT` |
| version | 2 | 1 |
| flags | 2 | `0xFF__` |
| n | 4 | stream count |
| header size | 4 | |

Optional tables follow, in this order: 4 bytes if `flags & 0x40`, `u16[n]` if `flags & 1`, `u32[n+1]` if `flags & 0x20`.

Then `u32 info[n]` (stream id in the low 29 bits, chunk count in the high 3), then every chunk descriptor as a `u64`: type in bits 56-63, size in bits 28-55, offset from the start of the bank in bits 0-27.

| Type | Role |
|---|---|
| `0x55` | data |
| `0x76` | format: samples, rate at +8, codec at +28, channels at +29 |
| `0x48` | streamed bank descriptor |
| `0xa3` | start sample of each block |
| `0xbd` | markers (16 bytes each: name hash, sample position) |
| `0x36` | peaks |
| `0x5c`, `0xb2` | on dialogue lines (facial animation) |

Codecs: `0x0B` Opus 48 kHz, `0x05` XMA2, `0x00`/`0x02` PCM.

Opus packets are stored in zero-padded **2048-byte pages** of `[u16 size][packet]`. A packet never spans two pages, and each page keeps at least 2 free bytes for a `0000` terminator. Cutscenes use full-band CELT, 20 ms frames, about 64 kb/s VBR, packets of at most 160 bytes.

### Multi-track streamed bank (chunk `0x48`)

- Descriptor: `u32 n_blocks`, `u32 block_size` (0x80000), `u32 n_tracks`, then 16 bytes per track: `u32 id`, `u32 samples`, `u16 headroom`, `u16 rate`, `u8 codec`, `u8 channels`, `u16 0xFFFF`.
- Blocks start at the `0x55` chunk, every `block_size` bytes. The last block is truncated in the file.

A block holds, in order:
1. 24 bytes per track: `FFFFFFFF`, `n_pages`, `skip`, `samples`, `0`, `0`.
2. One `u32[n_pages]` table per track: the track sample position of the first packet of each page.
3. Padding to the next multiple of 2048.
4. The pages of each track, track after track.

Exact decoding: a block with `skip` > 0 starts a **fresh** Opus decoder and drops its first `skip` samples (the overlap with the previous block, used as pre-roll); a block with `skip` = 0 goes on with the **same** decoder as the previous block. Join the blocks and cut to the declared sample count. A game capture matches only this: decoded with a fresh decoder, a `skip` = 0 block loses its first 2.5 ms, and the game's own music would have holes. A re-encoded `skip` = 0 block must therefore be encoded as the continuation of the previous one. `a3[b]` equals the first seek entry of block b plus `skip`, the same for every track.

**Keep the page layout.** At some shot changes the game does not seek by time: it plays pages by their position in the block. In cutscene 1, the shot that starts at 41.24 s played silence for exactly the span of the original pages 2 to 5 of block 4, because the re-encoded track had a different number of packets per page. A re-encoded track-block must therefore keep the original packet count per page, so that its header and seek table stay byte-identical; `rebuild_streamed.py` caps packet sizes to each page's budget to do so.

The page budget is set by the original audio: a page is always 2048 bytes, so a page where the English track was silent holds many small packets, down to about 7 kb/s for 2 s. French speech that falls there gets that budget. Cutting full-band CELT packets to that size crackles. `rebuild_streamed.py` shares the page budget by need (the size each packet wants, weighted by its loudness, so speech comes before the ambience under it) and codes each packet for its share: CELT full band (like the game's packets) from 44 kb/s, hybrid from 14 kb/s, SILK wide band below. The game ships only CELT packets, but the runners decode with libopus (VODKA: libopus 1.5.2), which plays every Opus mode.

### Speech bank (one line per stream)

Lines the game plays outside a cutscene's own bank (for example while a character walks in before a cutscene) come from speech banks: flags `0xFF02`, one Opus line per stream, read whole region by region (each stream's chunks are contiguous). A stream holds:

| Type | Content |
|---|---|
| `0x55` | pages of 160-byte CBR packets, 12 per page (64 kb/s) |
| `0x76` | sample count at +0 and +12 (the line plus the encoder lookahead) |
| `0xa3` | start sample of each page, then of the last packet |
| `0x36` | `u16` peak per 4096 samples, from the second window, at most 52056; `samples / 4096 - 1` of them |
| `0x5c` | lip sync (`RSC8` resource) |
| `0xb2` | facial: `u32` step (4800 samples), then `f32` levels in dB |
| `0xbd` | markers |

`rebuild_speech.py` rebuilds data, format, page starts and peaks for each French line and keeps the game's lip sync, facial and markers. A bank that grows is moved (`FTPATCH2`).

## String table (`0DRP`)

Subtitles and other texts are zlib streams (`78 da`) inside archives; decompressed, each one is a RAGE resource with magic `0DRP` at 0x10, version 0x7a, and pointers stored as `0x50000000 + offset`. The pointer at 0x38 leads to descriptors (`u32 type`, `u32 size`, `u64 pointer`; count at 0x48):

| Type | Content |
|---|---|
| `0x00000010` | strings: NUL-terminated UTF-8 with tags such as `~n~` (new line) and `~tone~` |
| `0x00000101` | hash map: groups of 16 control bytes (`hash & 0x7f`, `0x80` = empty) and 16 slots of `u32 hash, u32 0, u64 (index << 24) \| 1` |
| `0xa8478889` | entries: `u64 0`, `u64 (string offset << 20) \| flags` |

Each line is identified by the 32-bit hash of its label. `tools/strtbl.py` dumps a table.

## Patch `.ftp` (`FTPATCH1`)

| Offset | Size | Content |
|---|---|---|
| 0 | 8 | `FTPATCH1` |
| 8 | 8 | range offset in the archive |
| 16 | 8 | range length |
| 24 | 4 | CRC32 of the original range |
| 28 | 4 | CRC32 of the result |
| 32 | 4 | op count |
| 36 | 2 | archive name length |
| 38 | ... | archive name in UTF-8 (e.g. `story000.rpf`), then the ops |

Ops describe the new range in order:

| Type (u8) | Followed by | Effect |
|---|---|---|
| 1 | `u32 n`, `u32 source` | copy `n` bytes of the original range from `source` |
| 2 | `u32 n`, `n` bytes | insert these bytes |
| 3 | `u32 n` | `n` zero bytes |
| 4 | `u32 n`, `u32 source`, `n` bytes | these bytes XOR the original range from `source` (used for recompressed text, where every byte changes) |

The DLL rejects a patch when the original CRC does not match, an op leaves the range, the total length is wrong, or the result CRC does not match, and skips a patch whose range overlaps one already loaded. The archive is matched by file name, wherever it lives. Patch files are memory-mapped, and each game read gets only the ops it overlaps, so memory use does not grow with the number of patches.

## Patch `.ftp` with a moved entry (`FTPATCH2`)

Same as `FTPATCH1`, with `FTPATCH2` as magic and two more fields right after the archive name, before the ops:

| Size | Content |
|---|---|
| 8 | offset, in the `.rpf`, of the archive (`9FPR` header) whose index lists the entry |
| 8 | new length of the entry |

The range at offset 8 is the entry; its length at 16 is the original one, and the ops build the new length. Copy ops read the original entry.

An archive's index is encrypted and signed in the file, but the game keeps it decrypted in its memory once the archive is open (at startup): one 24-byte record per entry, `u64` offset from the archive start / 16 (low 40 bits), `u64` stored size / 16 (low 40 bits), `u64` size (low 44 bits). The DLL:

- reports the `.rpf` as bigger than it is (`NtQueryInformationFile`: standard, all, network open and stat information; `NtQueryDirectoryFile(Ex)`: directory listings such as `FindFirstFile`), by the room the moved entries need: the game and the runners refuse a read past the end of the file (VODKA checks every DirectStorage read against the size it got at open; the game asserts on it);
- places each moved entry past the real end, at 1 MiB steps; this depends only on the real size;
- verifies the moved entries in its own thread, not in a game read; once the game reads the archive's index (the game reads it once and keeps the records of every entry of the archive, so a line of any part of the story is moved at that time), reads all its memory once and points every copy of the records it finds to their new place and size (the game may keep more than one copy; about 1 s for 10 GB, in the background); it does so again whenever the game reads an index, which may make a new copy;
- sends each read of the new place to the original entry (a valid range of the same length) and fills the buffer from the patch;
- when the game reads the entry's original place anyway (through a copy it did not move), leaves that copy as it is for the rest of the session and logs it: the game already holds the original layout, and moving the copy then would send its next reads to the new entry with the old offsets (a crash seen on VODKA under Proton). That line plays in the original language.

Memory and time: the search reads 256 KB at a time through `ReadProcessMemory` and frees its buffer; the mover thread sleeps the rest of the time. The search looks up every moved entry at once (sorted keys behind a 64 Kbit filter) and a read finds its patches by binary search, so neither grows with the number of patches: `dll/tests/bench_move.c` measures both (1000 moved entries: all records moved in one pass of about 0.3 s over 1 GB, 1.9 µs per plain read, as with one). Only one archive may hold moved entries.

Patch files are named `<scene id>-<kind>-<archive>-<offset in hex>.ftp`, for example `ch01-cs01-audio-story000-164af0000.ftp` (kinds: `audio` for a scene's bank, `lines` for a speech bank): the scene id (`ch<chapter>-cs<cutscene>`, or `ch<chapter>-m<mission>`) makes them easy to find, and the archive and offset make them unique.

## Text file `.ftt`

UTF-8 text, one line per text: `<code> = <text>`, where the code is the 8 hex digits of the line's hash, as in the string table. `#` starts a comment line; spaces around `=` and at the end of a line are ignored. `~n~` is a line break and `~n~~m~` a change of speaker, as in the game's own text. When two files give the same code, the one read last wins.

The DLL loads every `<name>\*.ftt` at startup and hooks the game's text lookup (image `+0x37580d0`, `(ctx, code, flag, out)` returning a text object `{vtable, char *text}`). The game's lookup always runs; for one of our codes its answer is swapped for an object with the same vtable and our text, only when the vtable's text getter is the plain one (`mov rax, [rcx+8]`). The hook is a 5-byte jump written over the function's first instruction (or over a runner's `jmp [rip+0]` thunk, moved whole). If the code there is anything else, nothing is hooked and the game shows its own text.

With an empty file `<name>\textlog.on` next to the `.ftt` files, the DLL also logs every code the game looks up, once, with its text (`textlog <code>: <text>`), in the order they show: that is how to find the code of a line on screen.

Text files are named `<scene id>-text.ftt`, for example `ch01-cs01-text.ftt`.
