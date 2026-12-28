# CLAUDE.md

Notes for AI coding agents working on this repository. Human docs: [README.md](README.md) and [docs/](docs/).

French Touch is a dub mod: a DLL (`dll/`) loaded by a runner rewrites, on the fly, the audio banks and subtitle lookups of the scenes we dub. Python tools (`tools/`) turn a recording into a patch (`.ftp`) and subtitles (`.ftt`), one scene at a time (`scenes/<id>/scene.json`).

## Hard rules

- The game folder is read-only. Never write, move or rename anything in it; copy a file out before analysing it.
- Never commit game data or audio: banks, archives, extracted tracks, recordings, separations (see `.gitignore`). Patches ship as release assets only.
- The official subtitle text stays local, outside the repo. Only our own French lines go in `scenes/<id>/subtitles.txt`.
- No synthetic or cloned voices of the original actors, and no synthetic reverb: the echo of the French voice is computed from the game's own reverb tracks.
- Everything in the repo is in English (code, comments, logs, docs), except the top of the README, which is in French (addressing players with "vous") above a short English section. Keep the README short: details go to `docs/` and help to the Discord. Comments are sparse.
- No personal data in the repo.
- This is the reference French dub: external contributions are fixes only. Keep the code language-neutral and simple (see [docs/FORKING.md](docs/FORKING.md)).
- Keep the DLL light: players already fight the runners' memory use. No copies of banks in memory, temporary buffers freed, no sweep of the game's memory beyond what a feature needs; measure the footprint when changing it (`test_move` prints it), and the cost with many patches (`dll/tests/bench_move.c`: it must not grow with their number).
- Do not commit or push unless asked.

## Commands

```powershell
python -I tools\build_scene.py scenes\<id>\scene.json --game "<game folder>" --work work --dist dist
python -I tools\check_audio.py scenes\<id>\scene.json --work work
powershell -ExecutionPolicy Bypass -File dll\build.ps1 -Test -Scene <id> -Work work
powershell -ExecutionPolicy Bypass -File scripts\package_release.ps1 -Version <x.y.z>
```

Use a Python that has Demucs installed (`requirements.txt`), usually a venv. `build_scene.py` skips a step when its output already exists in `<work>/<id>/`: delete `dub/t<k>_dub.wav` to redo the echo of track k, `dub/t0_dub.wav` to redo the placement. Bank rebuild and patch writing always run.

## Pipeline

Every step is in [docs/PIPELINE.md](docs/PIPELINE.md); formats in [docs/FORMATS.md](docs/FORMATS.md); how to find a scene's bank in [docs/CAPTURE.md](docs/CAPTURE.md); subtitles in [docs/SUBTITLES.md](docs/SUBTITLES.md).

- A scene's tracks have roles in `scene.json`: voice, echo (reverb of the voice), music, sfx, audio_description. Only the voice and echo tracks are rebuilt.
- `place_dub.py` puts the French voice on the voice track; `echo_transfer.py` rebuilds the echo tracks. By default (`"echo": "replace"`) the echo tracks are split with Demucs: the English voice's echo is swapped for the French one's and the effects they carry stay. `"match_tone": true` is set by hand, only when the echo rings in game: brightness alone does not tell (the boat take is as bright as the gun scene and is fine without it).
- `find_bank.py` finds a recording's bank from its accompaniment, without a capture (docs/CAPTURE.md); it reads the whole archive, so it is slow (15 to 25 minutes). Run long tests like this one in parallel, each with its own output.
- Lines the game plays from a speech bank (one line per stream, outside the scene's bank) are dubbed by `rebuild_speech.py` (step 10, `"lines"` in `scene.json`), cut from `dub/dub_aligned.wav`, at the game's 64 kb/s. A bank that grows becomes an `FTPATCH2` patch: the DLL reports the `.rpf` bigger (runners refuse reads past the end of the file), serves the entry past its end and points the game's decrypted index record to it (docs/FORMATS.md). Only one archive may hold moved entries.
- Recordings are matched to the game by their music and effects (`align_dub.py`, `refine_cuts.py`). Shipped `segments_*.json` files skip that step; to test an alignment change, build a copy of a scene without its `segments` keys and compare the patch with the shipped one (it should be identical). A future voice-only recording (no music or effects) cannot be aligned this way.

## Checking a change

- The five chapter-1 scenes are the regression set: a tool change must keep all of them right.
- Judge audio on the full mix of all tracks (audio description excluded), never on one track alone.
- `check_audio.py` (also step 9 of `build_scene.py`) flags loud bursts, level drift on the echo tracks and lost effects. It only reports. A warning is a spot to listen to, not a reason to retune: a scene validated in game is the reference, and processing changes must not make any of the five scenes worse.
- `dll\build.ps1 -Test -Scene <id>` replays the game's reads through the DLL offline, speech-line patches included (`test_move` for a moved entry); it must report no FAIL.
- The final check is in game, done by a person.

## Releases

`release/CHANGELOG.md` has a section per version (What's new, Known issues, then "En bref" in French). Release notes list no cast (that is in `CREDITS.md`), give only the sums of the zip and of `SHA256SUMS.txt`, and do not name the game's publisher. `docs/CONTENT.md` gets a row per release.

The installer (`installer/install.ps1`) knows no runner by name: the player picks the runner's folder or its mods folder in a Windows folder dialog, and the choice is remembered in `%LOCALAPPDATA%\<name>\installs.txt` for updates. Which runners load the mod is in `docs/RUNNERS.md`, from reading their source: update it when a runner is tested in game or changes how it loads mods. The progress bar is typed by hand (`assets/progress.svg`, and the minutes in the README, in the French part and in the English section): an estimate of the dubbed share of the story's dialogue, to update when scenes are added.

Keep this file up to date when a rule, command or tool changes.
