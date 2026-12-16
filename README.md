<p align="center">
  <img src="assets/banner.png" alt="French Touch, le doublage français" width="100%">
</p>

<h1 align="center">French Touch</h1>

<p align="center">
  <b>A fan-made French dub for GTA VI on PC runners.</b><br>
  Voice actors record the scenes; a small native mod plays their voices while the game runs.
</p>

<p align="center">
  <img src="assets/progress.svg" alt="Story dubbed so far: about 1%" width="640"><br>
  <b>Early days: only about 13 minutes of chapter 1 are dubbed. The rest of the game plays in English for now.</b>
  <br>
  <b>Début du projet : seulement ~13 minutes du chapitre 1 sont doublées. Le reste du jeu se joue en anglais pour le moment.</b>
</p>

<p align="center">
  <a href="https://github.com/frenchievi/french-touch/releases/latest"><img src="https://img.shields.io/github/v/release/frenchievi/french-touch?label=version&color=e0408a" alt="Latest version"></a>
  <a href="https://github.com/frenchievi/french-touch/releases"><img src="https://img.shields.io/github/downloads/frenchievi/french-touch/total?label=downloads&color=ff9a4d" alt="Downloads"></a>
  <a href="https://github.com/frenchievi/french-touch/actions/workflows/build.yml"><img src="https://github.com/frenchievi/french-touch/actions/workflows/build.yml/badge.svg" alt="Build"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-GPL--3.0-5b2a86" alt="License: GPL-3.0"></a>
</p>

<p align="center">
  <a href="docs/CONTENT.md"><img src="https://img.shields.io/badge/dubbed%20scenes-5-e0408a?style=for-the-badge" alt="Dubbed scenes: 5"></a>
  <a href="CREDITS.md"><img src="https://img.shields.io/badge/voice%20actors-6-ff9a4d?style=for-the-badge" alt="Voice actors: 6"></a>
</p>

<p align="center">
  <a href="https://github.com/frenchievi/french-touch/releases/latest"><img src="https://img.shields.io/badge/Download-latest%20release-e0408a?style=for-the-badge" alt="Download the latest release"></a>
  &nbsp;
  <a href="#installation-en-français"><img src="https://img.shields.io/badge/Installation-en%20fran%C3%A7ais-5b2a86?style=for-the-badge" alt="Installation en français"></a>
  &nbsp;
  <a href="docs/CONTENT.md"><img src="https://img.shields.io/badge/What's-dubbed-ff9a4d?style=for-the-badge" alt="What is dubbed"></a>
</p>

<p align="center"><a href="#install">Install</a> · <a href="#installation-en-français">Installation en français</a> · <a href="#how-it-works">How it works</a> · <a href="#documentation">Documentation</a></p>

**This repository contains no game files, code or assets. The mod changes nothing on disk: it builds the dubbed audio from the player's own game files, as the game reads them.** It is an unofficial fan project, not affiliated with or endorsed by Rockstar Games or Take-Two Interactive.

## Status

The dub is added scene by scene, in story order; scenes that are not dubbed yet play in English as usual. What each release contains: [docs/CONTENT.md](docs/CONTENT.md).

> **The dub follows the story from the start.** To hear it, start a new game: move the `data\7952987A\saves` folder of your runner (for example `vodka\data\7952987A\saves` or `Larp\data\7952987A\saves`) somewhere safe, start the game, and enjoy. Put the folder back afterwards to get your progress back.

## Requirements

- GTA VI, Xbox Series build **v1.0.2.1**. On any other build the mod detects the difference and stays off.
- A runner that loads native `.dll` mods from a `mods` folder:

| Runner | Mods folder | Tested in game |
|---|---|---|
| [VODKA](https://github.com/skuza-oss/vodka) | `mods\` next to `vodka.exe` | Yes |
| [LarpCity](https://git.larpcity.xyz/larpcity/larp) | `mods\` in the `Larp` folder (next to `bin\`) | Yes |
| [MiniXS](https://github.com/Androtim/MiniXS) | `%LOCALAPPDATA%\larp\mods` (MiniXS runs larp from there, not from its own folder) | Yes |
| larp forks such as larp-amd | same layout as LarpCity | Not yet |

All of these use the same native loader, which comes from LarpCity, so the forks should work too.

Other runners may run the mod too: feel free to try, and [open an issue](../../issues/new) to tell us which runner works.<br>
*D'autres runners peuvent faire tourner le mod : n'hésite pas à essayer, et [ouvre une issue](../../issues/new) pour signaler un runner compatible.*

## Install

1. Download `french-touch-<version>.zip` from [Releases](../../releases/latest) and extract it anywhere.
2. Double-click `install.cmd`. It lists the runners it finds on your PC; pick one, several, or paste a folder. If your runner is not found, paste the path of its `mods` folder.
3. Start the game as usual. If your launcher has a Mods page, check that `french-touch` is enabled.

Manual install: copy the `mods` folder of the zip into your runner folder, or for MiniXS into `%LOCALAPPDATA%\larp` (see the table above). You should end up with:

```
mods\french-touch.dll
mods\french-touch\*.ftp      (audio, one file per dubbed scene)
mods\french-touch\*.ftt      (subtitles, one text file per scene)
```

To uninstall, double-click `uninstall.cmd`, or delete those two entries.

### Troubleshooting

The mod writes `mods\french-touch.log`. Attach it to any [issue](../../issues).

| Log line | Meaning |
|---|---|
| `ready (original and result verified, ...)` | Your game files were recognised; the dub will play |
| `read #N replaced` | The game is reading the dubbed audio |
| `original CRC mismatch` | Different game build; the mod stays inactive |
| `overlaps ... skipped` | Two patches change the same bytes (mixed versions in the folder); reinstall |
| `already modified ... hook skipped` | Another mod hooks file reads (for example iospy); disable it |
| `no patch found` | The `french-touch` folder is missing next to the DLL |
| `text: hooked the text lookup` | Subtitles will be served by the mod |
| `text: unexpected code at image+...` | Different game build or another mod on the same function; subtitles stay official |

## Installation en français

> **Le doublage n'en est qu'au début :** environ 13 minutes du chapitre 1 sont en français (à peu près 1 % de l'histoire). Le reste du jeu est en anglais pour l'instant.

1. Télécharge `french-touch-<version>.zip` dans [Releases](../../releases/latest) et extrais-le où tu veux.
2. Double-clique sur `install.cmd`. Il liste les runners trouvés sur ton PC (VODKA, LarpCity, MiniXS…) : choisis-en un, plusieurs, ou colle le chemin d'un dossier. Si ton runner n'est pas trouvé, colle le chemin de son dossier `mods`.
3. Lance le jeu comme d'habitude. Si ton launcher a une page Mods, vérifie que `french-touch` est activé.

> **Le doublage suit l'histoire depuis le début.** Ce que contient chaque version : [docs/CONTENT.md](docs/CONTENT.md). Pour l'entendre, commence une nouvelle partie : déplace le dossier `data\7952987A\saves` de ton runner (par exemple `vodka\data\7952987A\saves` ou `Larp\data\7952987A\saves`) dans un endroit sûr, lance le jeu et profite. Remets le dossier ensuite pour retrouver ta progression.

Installation à la main : copie le dossier `mods` de l'archive dans le dossier de ton runner, ou pour MiniXS dans `%LOCALAPPDATA%\larp` (voir le tableau plus haut). Pour désinstaller : `uninstall.cmd`, ou supprime `mods\french-touch.dll` et le dossier `mods\french-touch`.

En cas de problème, joins le fichier `mods\french-touch.log` à ton signalement dans [Issues](../../issues). La ligne `ready (original and result verified, ...)` veut dire que le mod a reconnu tes fichiers ; `original CRC mismatch` veut dire que ta version du jeu n'est pas prise en charge (le mod reste alors inactif).

Tu veux participer au doublage ? Contacte le responsable du projet sur Fluxer : `frenchievi#5813`.

## How it works

1. At startup the runner loads `french-touch.dll`, which reads the patches in `mods\french-touch\*.ftp` and the subtitles in `mods\french-touch\*.ftt`.
2. The first time the game opens a patched archive, the DLL checks the CRC32 of the original range in the player's files and of the French result.
3. Every game read that touches that range is changed on the fly (`NtReadFile` hook): only the bytes read are rebuilt, nothing is kept in memory. Everything else is untouched.
4. Subtitles do not go through the archive: when the game looks up a line we adapted, the DLL hands it our text instead (hook on the game's text lookup). Lines have no length limit.

A `.ftp` patch holds our new bytes plus "copy this range from the original" instructions; there is one per dubbed scene, named after it: `ch01-cs01-audio-story000-164af0000.ftp`. A `.ftt` file is plain text, one `<code> = <text>` per line: `ch01-cs01-text.ftt`. Details in [docs/FORMATS.md](docs/FORMATS.md) and [docs/DISTRIBUTION.md](docs/DISTRIBUTION.md).

## Building from source

Requirements: Windows, [MSYS2](https://www.msys2.org/) with `mingw-w64-x86_64-gcc` and `mingw-w64-x86_64-opus`, Python 3.9+, ffmpeg on `PATH`.

```powershell
pip install -r requirements.txt
powershell -ExecutionPolicy Bypass -File dll\build.ps1
python -I tools\build_scene.py scenes\ch01-cs01\scene.json --game "<game folder>"
powershell -ExecutionPolicy Bypass -File dll\build.ps1 -Test
powershell -ExecutionPolicy Bypass -File scripts\package_release.ps1 -Version 0.4.0
```

`build_scene.py` needs your own copy of the game (read only) and the scene recording in `input\`. Every step is described in [docs/PIPELINE.md](docs/PIPELINE.md).

## Documentation

| Document | Content |
|---|---|
| [CONTENT.md](docs/CONTENT.md) | What each release contains |
| [PIPELINE.md](docs/PIPELINE.md) | From a recording to a patch: every step and tool |
| [FORMATS.md](docs/FORMATS.md) | AWC streamed banks, string tables, the `.ftp` and `.ftt` formats |
| [CAPTURE.md](docs/CAPTURE.md) | Finding which files a scene reads, with iospy |
| [SUBTITLES.md](docs/SUBTITLES.md) | Where the cutscene subtitles live and how to replace them |
| [DISTRIBUTION.md](docs/DISTRIBUTION.md) | What is published, and where |
| [FORKING.md](docs/FORKING.md) | Making a dub in another language from this repository |

| Folder | Content |
|---|---|
| [`dll/`](dll/) | The mod (C, MinGW) and its offline test |
| [`tools/`](tools/) | Python production tools |
| [`scenes/`](scenes/) | One folder per dubbed scene (`ch<chapter>-cs<cutscene>`, `ch<chapter>-m<mission>`): bank position, track roles, alignment, subtitles |
| [`installer/`](installer/) | Player installer |
| [`devtools/iospy/`](devtools/iospy/) | Read logger used to find a scene's files |
| [`scripts/`](scripts/), [`release/`](release/) | Release packaging, changelog and release notes template |

## Contributing

This repository is the reference French dub and its content is curated by the project team. Bug reports and pull requests that fix something (code, installer, docs) are welcome; new scenes, dialogue or other languages are not accepted here. To add your own dialogue or make a dub in another language, fork it: [docs/FORKING.md](docs/FORKING.md) lists what to change.

Voice actors who want to join the French dub can contact the project owner on Fluxer: `frenchievi#5813`.

## License and credits

French Touch, Copyright (C) 2026 Frenchie. The code is released under the [GNU General Public License v3.0](LICENSE). Voice recordings belong to their performers and are not covered by that license; they are only distributed inside release patches, with the performers' permission.

Voice cast and third-party tools are listed in [CREDITS.md](CREDITS.md).
