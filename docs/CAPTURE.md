# Capture

`devtools/iospy/iospy.c` is a DLL loaded by the runner like any mod. It logs every read the game makes from `.rpf` archives (time, file, offset, length, thread) and changes nothing. Matched against an index of the AWC banks, the log tells which sounds a scene uses.

> iospy and the mod DLL hook the same function: enable only one at a time.

## Build

```powershell
gcc -O2 -Wall -shared -o dist\iospy.dll devtools\iospy\iospy.c -static-libgcc "-Wl,--kill-at"
```

`devtools/iospy/test_iospy.c` checks it offline.

## Capture

1. Copy `iospy.dll` into the runner's `mods` folder and move the mod DLL out (or rename it to `.off`).
2. Start the game and press **F8** at the start and end of the scene. Each press beeps and adds a `MARK` line.
3. Quit the game. The log is `mods\iospy-YYYYMMDD-HHMMSS.csv`.

## Analysis

The tools work on a copy of the archive, never on the game folder:

```powershell
python -I tools\index_audio.py <copy of audio.rpf> out\index
python -I tools\index_streamed.py <copy of audio.rpf> out\index
python -I tools\map_reads.py <log> <copy of audio.rpf> out\index out\capture --extract
python -I tools\analyse_capture.py <log> <copy of audio.rpf> out\index [from_ms] [to_ms]
```

A cutscene bank shows as one header read followed by 524288-byte block reads during the scene. In another archive, look for `ADAT` at the first read offset.

## Speech lines

Lines that stay in English while the rest of a scene is dubbed (in `ch01-cs02`, the office before the cutscene) come from a speech bank: a bank with flags `0xFF02` and one short Opus stream per line, read region by region when each line plays (a few reads of 10 to 30 KB, at the marks). `awc.py` lists its streams; decode them with `awc_extract.py` to match each one with its line.

`scene.json` also needs the offset of the archive that lists the bank inside the `.rpf` (the DLL moves the bank when it grows): it is the last `9FPR` header before the bank in `rpf9.csv`, written by `index_audio.py`. Then add the bank to `"lines"` ([PIPELINE.md](PIPELINE.md#notes)).

## Without a capture (find_bank)

When the recording is a take mixed over the game's sound (music, effects), the bank can be found from the recording alone:

```powershell
python -I tools\index_audio.py <game folder>\pack\story000\story000.rpf out\index_story000
python -I tools\index_streamed.py <game folder>\pack\story000\story000.rpf out\index_story000
python -I tools\find_bank.py <recording> --game "<game folder>" --rpf pack/story000/story000.rpf --index out\index_story000
```

The first two lines index the archive once (read only). `find_bank.py` matches the recording's accompaniment against every streamed bank, about 15 to 25 minutes for story000, and prints the best banks with the `bank_offset`, `bank_size` and `bank_crc32` to put in `scene.json`. On the six chapter-1 recordings the right bank comes first every time. When it does not stand out clearly (the second parole interview, a quiet room with no music track, comes first by a hair: 11.8 against 11.2), it prints a short list: align the recording on each, or capture. It cannot find a single short line or a voice-only recording: there is no game sound to match.

## Which native starts a line (natspy)

`devtools/natspy/natspy.c` is a DLL that hooks the script VM's native call site (`image+0x3de7503`, found by the Deezer Radio mod) and logs the natives the mission scripts call. It runs next to the mod DLL.

```powershell
gcc -O2 -Wall -shared -o dist\natspy.dll devtools\natspy\natspy.c -static-libgcc -lpsapi "-Wl,--kill-at"
```

1. Copy `natspy.dll` into the runner's `mods` folder, next to the mod DLL, with `textlog.on` in the mod's folder.
2. Play the scene. Press **F8** just before the lines and again after them: every native call in between goes to `natspy-*.bin` (64 bytes a call, several MB a second). Strings passed to natives are logged all the time in `natspy-*.csv`.
3. Match the capture with the subtitle keys of the mod log:

```powershell
python -I tools\natspy_match.py mods\natspy-<time>.csv mods\french-touch.log --streams out\index\streams.csv out\index_story000\streams.csv
```

It lists the natives that get a subtitle key or its label, and for those calls the other arguments that are sound ids of the index. `devtools/natspy/test_natspy.c` checks the DLL offline.

What it showed on the boat conversation of chapter 1: no native gets a subtitle key or a sound id, so the game links a line to its text and sound inside its own code. Natives `+29cc670` and `+44c1ed0` are called about 40 ms after each line starts, with a 64-bit speaker id (one per character), not a line id. Scripted lines are named by strings such as `STORY000.SPEECH.SCRIPTED.<group>\<NAME>`. Scripted conversations like this one play from streamed banks, like cutscenes, so they are found with iospy and dubbed the same way.

Other research tools:

| Tool | Use |
|---|---|
| `scan_magics.py` | known format signatures in a file |
| `awc.py` | chunks of one bank |
| `awc_extract.py` | simple streams to WAV |
| `stem_relations.py` | how much of each track derives from another (finds echo tracks) |
| `strtbl.py` | dump a decompressed string table |
