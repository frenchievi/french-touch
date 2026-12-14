# Distribution

## In the repository

Code (DLL, installer, tools), scene files (offsets, CRCs, alignments) and documentation. No game file: `.rpf`, `.awc`, audio and video are all excluded by `.gitignore`, and so are actor recordings (`input/`) and working files (`work/`).

## In releases

One zip per version, built by `scripts/package_release.ps1`: the DLL, the `.ftp` patches, the `.ftt` subtitle files, the installer and a README. Patches are never committed.

The checksums are not in the zip: a modified zip could carry modified checksums. The script writes them to `dist/<name>-<version>-SHA256SUMS.txt` (the zip, then every file in it), to attach to the release next to the zip.

The same script writes the release notes, `dist/<name>-<version>-notes.md`, to paste into the GitHub release: the version's section of `release/CHANGELOG.md` (write it before packaging), install and report instructions, and the SHA-256 of the zip and of the checksum file. The notes do not list the voice cast (it is in `CREDITS.md`, linked from the notes) nor the checksum of every file (they are in the checksum file). The release title is printed at the end. To fix the notes of a release already published, edit the changelog and run the script with `-NotesOnly`: it rewrites the notes and the checksum file without rebuilding the zip, so the published checksums stay valid.

Assets of a release: the zip and the checksum file.

A patch holds:

- copy instructions from the player's own installation, for most of the bytes, including every track that is not dubbed (music, separate SFX, audio description) and every block of a dubbed track that did not change;
- for subtitles, the edited table XORed with the player's original block, which is meaningless without it;
- new bytes: block headers, seek tables, and the re-encoded dubbed tracks. On the game's voice track the voices share the track with a few close sound effects, and the echo tracks carry the scene's reverb, so the re-encoded tracks contain the dubbed voices mixed with that ambience.

## Voice actors

Recordings belong to their performers. Before each release:

- get their written agreement for publication;
- add them to `CREDITS.md` if they want to be credited.

## Before the first public push

- Keep the project clearly unofficial: no game logo or brand art in the repository. The only game image is the blurred cutscene frame behind `assets/banner.png`, the project banner (also used on PortWatch).
- Check that no ignored file slipped in: `git status --ignored` before the first commit.
