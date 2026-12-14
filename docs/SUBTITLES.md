# Subtitles

Status: the cutscene 1 table is confirmed in game; its lines are adapted to the dub in `scenes/ch01-cs01/subtitles.txt`.

## Where they are

The subtitles of the first cutscene are one zlib-compressed string table in `pack\story000\story000.rpf`, the same archive as the audio:

| | |
|---|---|
| Offset | `0x35a131010` |
| Compressed | 3168 bytes (`78 da`) |
| Decompressed | 7504 bytes, 98 lines |
| Read | about 3 s after the cutscene audio starts |

The table follows the game language, so a capture made with the game in French reads the official French subtitles. Tables for other languages sit at other offsets; a new iospy capture in that language finds them. The format is described in [FORMATS.md](FORMATS.md#string-table-0drp).

## Size limits

1. **The decompressed size is fixed.** The string blob can only grow up to the hash map that follows it: about 10 bytes, or about 30 when identical strings are shared. Beyond that, `text_patch.py` stores the longest lines in the empty slots of the hash map (480 bytes in cutscene 1): a lookup stops at an empty control byte and never reads the slot itself.
2. **The compressed stream must fit in 3168 bytes.** zlib level 9 gives 3217 bytes even for the unmodified table; Zopfli gives about 2990, which leaves room for longer lines.
3. **The size must be exact.** The stream is padded to 3168 bytes with standard empty deflate blocks.

In practice the adapted lines can be about 250 bytes longer in total than the official ones.

## Building a patch

Add a `subtitles` entry to the scene file and `build_scene.py` writes the patch next to the audio one (`<scene id>-subs-<archive>-<offset>.ftp`):

```json
"subtitles": {"offset": "0x35a131010", "size": 3168, "crc32": "3b34510e",
              "edits": "subtitles.txt"}
```

`subtitles.txt` has one line per subtitle, `<code> = <text>`, for example `aa4d882b = New line here.` (`#` starts a comment; a `.json` map works too). List the hashes and current lines with:

```powershell
python -I tools\strtbl.py <decompressed table> lines.tsv
```

`text_patch.py` does the same from the command line (`--game`, `--rpf`, `--off`, `--size`, `--crc`); `{"__upper__": true}` upper-cases every line, as a visual test. It needs Zopfli (`pip install zopfli`).

The edited table is recompressed to the exact original size, and the patch stores it XORed with the player's original block (op 4 in [FORMATS.md](FORMATS.md#patch-ftp-ftpatch1)): on its own the patch is noise, and only the player's files turn it back into a table.

## Notes

- The table likely covers the whole intro sequence, beyond the part dubbed so far.
- The engine does not checksum the blocks it reads: both the audio patch and the recompressed subtitle table load fine.
- Lines stored in the empty hash-map slots display normally in game.
- Subtitles show in the order of `subtitles.txt` only because that file follows the cutscene; the game picks each line by its code.
