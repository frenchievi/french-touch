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

Other research tools:

| Tool | Use |
|---|---|
| `scan_magics.py` | known format signatures in a file |
| `awc.py` | chunks of one bank |
| `awc_extract.py` | simple streams to WAV |
| `stem_relations.py` | how much of each track derives from another (finds echo tracks) |
| `strtbl.py` | dump a decompressed string table |
