# Forking for another language

This repository only ships the reference French dub; other languages and personal additions live in forks. The code is not tied to French: the DLL, the installer and the tools work the same for any dub. A fork mostly changes names and content.

## Rename

| Where | What |
|---|---|
| `dll/build.ps1`, `scripts/package_release.ps1` | `$Name` default (`french-touch`) |
| `.github/workflows/build.yml` | `NAME` |
| `README.md`, `release/README.txt`, `CREDITS.md` | project name, text, and the local-language install section |

The DLL takes its name from its own file: `my-dub.dll` reads its patches from `mods\my-dub\` and logs to `mods\my-dub.log`. The installer takes the name from the DLL it ships. The patch format (`FTPATCH1`) stays as is.

## Content

- Put the recordings in `input/<id>/` and point the `dubs` entries of each `scenes/<id>/scene.json` at them (one entry per recording).
- Remove the `"segments"` key of each entry so the alignment runs on your recordings.
- Subtitle tables depend on the game language: capture them again with the game set to your language ([SUBTITLES.md](SUBTITLES.md)).

Bank offsets, CRCs and track roles describe the game, not the language, so they stay valid. Keep the scene ids and the patch names: they come from the game's structure.

## Limits

Two dub mods built from this one cannot run at the same time: both hook the same functions with a 14-byte absolute jump (`FF 25`), and the second one logs `hook skipped` and stays off.

A security product or a runner that hooks the same `ntdll` function with a rel32 jump (`E9`, as ESET's `ebehmoni.dll` does on `NtClose`) is fine: the DLL chains on top of it, rewriting only the first 5 bytes and calling the other hook through its trampoline (the log says `hook chained successfully` and shows the hops). Any other prologue is refused (`hook skipped`) and the mod stays off.
