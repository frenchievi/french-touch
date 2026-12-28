# Pipeline

From a scene recording to a `.ftp` patch.

## Requirements

- Windows, Python 3.9+, `pip install -r requirements.txt` (numpy, PyTorch CPU, Demucs, Zopfli).
- `ffmpeg` and `ffprobe` on `PATH`.
- MSYS2 with `pacman -S mingw-w64-x86_64-gcc mingw-w64-x86_64-opus`. libopus is loaded from `C:\msys64\mingw64\bin`, or from `OPUS_DLL_DIR`.
- A copy of the game at the supported build. It is only read.
- The scene recording in `input/<id>/` (ignored by git), where `<id>` is the scene id, for example `ch01-cs01`.

## Command

```powershell
python -I tools\build_scene.py scenes\ch01-cs01\scene.json --game "<game folder>"
```

Working files go to `work/<id>/` and the patches to `dist/patches/`, as `<id>-audio-<archive>-<offset>.ftp`, `<id>-lines-<archive>-<offset>.ftp` and `<id>-text.ftt`; both folders are ignored by git. A step whose output already exists is skipped: delete it from `work/` to run it again.

## Steps

| # | Step | Tool | Output in `work/<id>/` |
|---|---|---|---|
| 1 | Read the bank from the archive, check CRC32 | `build_scene.py` | `bank_original.awc` |
| 2 | Sample-exact decode of every track | `streamed_exact.py` | `stems/t<k>_<id>.wav` |
| 3 | Voice separation of the game voice track and of the recording (and of the reverb tracks, unless `"echo": "add"`) | Demucs `htdemucs` | `separation/` |
| 4 | Align the recording to the game timeline, cuts included | `align_dub.py`, `refine_cuts.py` | `segments_<recording>.json` |
| 5 | Place the dub on the voice track instead of the English voice | `place_dub.py` | `dub/t0_dub.wav`, previews |
| 6 | Replace the English reverb with the dub's | `echo_transfer.py` | `dub/t1_dub.wav`, `dub/t5_dub.wav` |
| 7 | Re-encode with the original page layout, rebuild the bank at the same size, write the patch ([why](FORMATS.md#multi-track-streamed-bank-chunk-0x48)) | `rebuild_streamed.py` | `bank_dub.awc`, `dist/patches/<id>-audio-*.ftp` |
| 8 | Decode like the game and compare with the target | `verify_bank.py` | report |
| 9 | Compare the rebuilt tracks with the game's: bursts, echo level, lost effects (reports only) | `check_audio.py` | warnings |
| 10 | Speech lines, if the scene has `lines`: cut each line from the placed French voice, rebuild the speech bank at 64 kb/s, as long as it needs ([format](FORMATS.md#speech-bank-one-line-per-stream)) | `rebuild_speech.py` | `lines-<offset>/`, `dist/patches/<id>-lines-*.ftp` |
| 11 | Subtitles, if the scene has a `subtitles` entry ([SUBTITLES.md](SUBTITLES.md)) | `build_scene.py` | `dist/patches/<id>-text.ftt` |

### Notes

- **Alignment (4).** The recording's accompaniment (no voice) is matched against the game's music and SFX in 3 s windows; a cut in the recording shows as a jump in offset. A quiet take (voices in a silent room) only matches in a few windows, so the offset is not picked window by window: a Viterbi path over the whole take keeps one offset unless many windows confirm a jump, and only moves forward (a take skips parts of the game, it does not replay them). Each segment is then aligned to the sample (median over 6 s pieces with a clear match, so a repeating engine sound does not mislead it) and each cut is located exactly. On the five chapter-1 scenes, ignoring their shipped segments, this lands within 0.5 ms of them. Each recording is aligned on its own, so a long cutscene can come in several recordings: `"dubs"` in `scene.json` lists them, each with its `file` and, once aligned, the `segments` file shipped with the scene (which skips this step). Recordings must not overlap in game time; each one gets its own level match to the English voice.
- **Placement (5).** New voice track = game voice track - English voice (Demucs) + aligned dub, so the close SFX of that track stay. The dub level is matched to the English one, and a local limiter handles peaks inside the dubbed span only. Each dubbed line is then matched to the level of the English voice around it (`line_level`), and the scene's `line_gains` raise lines spoken too softly to be heard over the game's music. With `"match_tone": true` the dub first gets the long-term spectrum of the English voice (third-octave bands, at most 9 dB), so a recording much brighter than the original does not make the echo tracks ring. Where an English line runs past the end of the recording (a line cut off by a video edit), its English voice is removed as well, up to 1.5 s (`english_edge_max_s`).
- **Echo (6).** A convolutive transfer function from the voice track to each reverb track is estimated over 4 s windows and applied to the difference (new voice - old voice). No echo is added where the game mutes the track. Each window's gain is capped, per frequency, at the reverb/voice power ratio of the whole span plus 6 dB, so noise in a dub recording cannot blow up in the echo. By default (`"echo": "replace"`), Demucs also splits each reverb track: its voice part is removed wherever the voice track was dubbed, and the echo of the French voice alone (high-passed at 80-120 Hz) is added in its place. The sound effects the reverb tracks carry stay, and so does the echo of any line left in English. `"echo": "add"` keeps the reverb tracks as they are and only adds the echo of the difference: the English echo stays under the French one (the boat scene uses it, validated that way).
- **Bank (7).** Same block count, same overlaps, same file size. Blocks where a track did not change keep their original packets. A re-encoded track-block keeps the original number of packets in each page, so its header and seek table do not change; where the dub is denser than the English (speech over an English silence), packets are coded for the smaller budget of their page, with Opus's speech modes when it is very small. A block without overlap is encoded as the continuation of the previous one, as the game decodes it. A block drops below 64 kb/s only if it would not fit otherwise.
- **Speech lines (10).** Some lines of a scene are not in its bank: the game plays them from a speech bank, one line per stream (in `ch01-cs02`, the five lines in the office before the cutscene). `"lines"` in `scene.json` lists each such bank (offset, size, CRC32, and the offset of the archive inside the `.rpf` that lists it) and the span of each line in the scene's game time, read off `dub/dub_aligned.wav`. Each line is cut there (8 ms fades), matched to the English line's level and encoded like the game's (160-byte CBR packets, 12 per page). A French line can be longer than the English: the bank then grows, and the DLL moves it ([FTPATCH2](FORMATS.md#patch-ftp-with-a-moved-entry-ftpatch2)). The game cuts a line short when a cutscene starts over it.
- **Music leak.** A dub extracted from a mixed video still carries some game music. `cancel_leak.py` (`leak_refs` in the scene file) can attenuate it, with a small gain. Clean actor recordings are by far the best source.

## Offline DLL test

```powershell
powershell -ExecutionPolicy Bypass -File dll\build.ps1 -Test
```

The test takes the audio patch of a scene (`-Scene`, default `ch01-cs01`), creates a sparse fake `story000.rpf` with the original bank at its offset, then checks every way the game reads: synchronous, positional, asynchronous, straddling the edges, and outside the range. It also replays the reads of the runners' native modes: one merged read over the whole range, sector-aligned reads and re-reads on an unbuffered handle, a read on a handle bound to a completion port without an event (such a handle is only signalled once the packet is taken, so the DLL waits on an event of its own), and `NtReadFile` at the file pointer. `test_chain.exe` replays the same reads with `NtClose` and `NtReadFile` already hooked by another product (a 5-byte `E9` jump, as ESET does): the DLL must chain on top of that hook and keep it running. `test_ft.exe` can be run by hand on any patch: `test_ft <dll> <fake archive> <original range> <expected range> <offset>`. A scene's speech-line patches are tested too: a moved one with `test_move.exe` (`test_move <dll> <fake archive> <original entry> <expected entry> <patch>`), which plants the game's index record in memory and checks that it is moved, that the archive is reported big enough, and every way of reading the new place.

## Adding a scene

1. Find the bank the scene reads, with an iospy capture ([CAPTURE.md](CAPTURE.md)).
2. Create `scenes/<id>/scene.json` from the `ch01-cs01` one, with `id` set to the folder name (`ch<chapter>-cs<cutscene>` or `ch<chapter>-m<mission>`): archive, offset, size, CRC32 and the role of each track. Listen to the tracks and use `stem_relations.py` to tell them apart.
3. If lines of the scene play in English while the rest is dubbed, they come from a speech bank: find it in the capture (a bank of one-line streams read when they play) and add it to `"lines"` ([CAPTURE.md](CAPTURE.md#speech-lines)).
4. Run `build_scene.py`, listen to the previews in `work/<id>/dub/`, then test in game.
