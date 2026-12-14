# Subtitles

Status: the lines of cutscene 1 are adapted to the dub in `scenes/ch01-cs01/subtitles.txt` and served by the DLL; tested in game.

## How the mod replaces them

The DLL hooks the game's text lookup and answers with our text for the codes listed in `mods\french-touch\*.ftt` ([FORMATS.md](FORMATS.md#text-file-ftt)). The archive is not touched, so a line can be as long as needed, and a code the game uses anywhere else (menus, phone, missions) can be replaced the same way.

To find the code of a line, create an empty file `mods\french-touch\textlog.on`, play the scene, and read `mods\french-touch.log`: every code the game looks up shows once, with its text, in order. Delete the file afterwards.

## Where they are

The subtitles of the first cutscene are one zlib-compressed string table in `pack\story000\story000.rpf`, the same archive as the audio:

| | |
|---|---|
| Offset | `0x35a131010` |
| Compressed | 3168 bytes (`78 da`) |
| Decompressed | 7504 bytes, 98 lines |
| Read | about 3 s after the cutscene audio starts |

The table follows the game language, so a capture made with the game in French reads the official French subtitles. Tables for other languages sit at other offsets; a new iospy capture in that language finds them. The format is described in [FORMATS.md](FORMATS.md#string-table-0drp).

## Building

Add a `subtitles` entry to the scene file and `build_scene.py` writes `<scene id>-text.ftt` next to the audio patch:

```json
"subtitles": {"edits": "subtitles.txt"}
```

`subtitles.txt` has one line per subtitle, `<code> = <text>`, for example `aa4d882b = New line here.` (`#` starts a comment; a `.json` map works too). List the hashes and current lines of a table with:

```powershell
python -I tools\strtbl.py <decompressed table> lines.tsv
```

## Patching the table instead

Before the text hook, the mod rewrote the table itself, with `text_patch.py` (`--game`, `--rpf`, `--off`, `--size`, `--crc`; it needs Zopfli). It still works for a fork that wants no code hook, within tight limits:

1. **The decompressed size is fixed.** The string blob can only grow up to the hash map that follows it; `text_patch.py` stores the longest lines in the empty slots of the hash map (480 bytes in cutscene 1).
2. **The compressed stream must fit in the original size** (3168 bytes for cutscene 1). Zopfli leaves room for about 250 more bytes of text than the official lines.
3. **The size must be exact.** The stream is padded with empty deflate blocks, and the patch stores it XORed with the player's original block (op 4 in [FORMATS.md](FORMATS.md#patch-ftp-ftpatch1)).

The archive index is encrypted and fixes the size of every entry, so the table cannot simply grow.

## Notes

- The table likely covers the whole intro sequence, beyond the part dubbed so far.
- The engine does not checksum the blocks it reads: both the audio patch and a recompressed subtitle table load fine.
- Subtitles show in the order of `subtitles.txt` only because that file follows the cutscene; the game picks each line by its code.
