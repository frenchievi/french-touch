<p align="center">
  <img src="assets/banner.png" alt="French Touch, le doublage français" width="100%">
</p>

<h1 align="center">French Touch</h1>

<p align="center">
  <b>Le doublage français de GTA VI, fait par des fans, sur PC.</b><br>
  Des comédiens enregistrent les scènes ; un petit mod fait entendre leurs voix pendant que vous jouez.
</p>

<p align="center">
  <a href="https://github.com/frenchievi/french-touch/releases/latest"><img src="https://img.shields.io/github/v/release/frenchievi/french-touch?label=version&color=e0408a" alt="Version"></a>
  <a href="https://github.com/frenchievi/french-touch/releases"><img src="https://img.shields.io/github/downloads/frenchievi/french-touch/total?label=downloads&color=ff9a4d" alt="Downloads"></a>
  <a href="https://github.com/frenchievi/french-touch/actions/workflows/build.yml"><img src="https://github.com/frenchievi/french-touch/actions/workflows/build.yml/badge.svg" alt="Build"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-GPL--3.0-5b2a86" alt="License: GPL-3.0"></a>
</p>

<p align="center">
  <img src="assets/progress.svg" alt="Histoire doublée : environ 1 %" width="640"><br>
  <b>Début du projet : environ 14 minutes du chapitre 1 sont doublées. Le reste du jeu se joue en anglais pour le moment.</b>
</p>

<p align="center">
  <a href="https://discord.gg/5GrSkdyaMS"><img src="assets/discord.svg" alt="Rejoindre le Discord" width="480"></a><br>
  <a href="https://discord.gg/5GrSkdyaMS">discord.gg/5GrSkdyaMS</a>
</p>

## Installation

Il vous faut GTA VI **version Xbox Series v1.0.2.1**, lancé sur PC avec un runner qui charge les mods d'un dossier `mods` : [VODKA](https://vodka.build), [LarpCity](https://larpcity.xyz), Tequila, Mandy, vodka-continued et la plupart des autres. La liste des runners vérifiés et leurs particularités : [docs/RUNNERS.md](docs/RUNNERS.md). Sur une autre version du jeu, le mod se désactive tout seul.

1. Téléchargez `french-touch-<version>.zip` dans les [Releases](../../releases/latest) et extrayez tout le zip.
2. Double-cliquez sur `install.cmd` et choisissez le dossier de votre runner (celui de son `.exe`) ou son dossier `mods` dans la fenêtre qui s'ouvre. L'installateur s'en souvient pour les mises à jour.
3. Lancez le jeu comme d'habitude. Si votre launcher a une page Mods, vérifiez que `french-touch` est activé.

> **Le doublage suit l'histoire depuis le début : commencez une nouvelle partie.** Déplacez le dossier `data\7952987A\saves` de votre runner dans un endroit sûr, lancez le jeu, puis remettez le dossier pour retrouver votre progression.

Pour désinstaller : `uninstall.cmd`. Un problème ? Passez sur le [Discord](https://discord.gg/5GrSkdyaMS) avec le fichier `mods\french-touch.log`.

Ce qui est doublé dans chaque version : [docs/CONTENT.md](docs/CONTENT.md). Les comédiens : [CREDITS.md](CREDITS.md). Vous voulez doubler ? Les castings se passent sur le Discord.

*Projet de fans non officiel. Ce dépôt ne contient aucun fichier du jeu : le mod ne modifie rien sur le disque, il construit le doublage à partir de vos propres fichiers, au moment où le jeu les lit.*

---

## English

**French Touch** is a fan-made French dub for GTA VI on PC runners. Voice actors record the scenes; a small native mod plays their voices, with matching subtitles, while the game runs. About 14 minutes of chapter 1 are dubbed so far; the rest of the game plays in English.

**Install.** Needs the Xbox Series build v1.0.2.1 and a runner that loads native mods from a `mods` folder (VODKA, LarpCity, Tequila, Mandy, vodka-continued and most others: see [docs/RUNNERS.md](docs/RUNNERS.md)). Download the zip from [Releases](../../releases/latest), extract it, run `install.cmd`, and start a new game to hear the dub. On any other build the mod stays off.

**Problems.** The mod writes `mods\french-touch.log`: attach it to an [issue](../../issues), or ask on [Discord](https://discord.gg/5GrSkdyaMS).

**How it works.** The runner loads `french-touch.dll`, which changes the game's reads of the dubbed audio banks on the fly (checked against CRC32, nothing kept in memory) and serves our subtitles when the game looks them up. No file is modified on disk, and the repository holds no game data.

<details>
<summary><b>Documentation, building, contributing</b></summary>

| Document | Content |
|---|---|
| [CONTENT.md](docs/CONTENT.md) | What each release contains |
| [PIPELINE.md](docs/PIPELINE.md) | From a recording to a patch: every step and tool |
| [FORMATS.md](docs/FORMATS.md) | Audio banks, string tables, the `.ftp` and `.ftt` formats |
| [CAPTURE.md](docs/CAPTURE.md) | Finding which files a scene reads |
| [SUBTITLES.md](docs/SUBTITLES.md) | Where the subtitles live and how to replace them |
| [DISTRIBUTION.md](docs/DISTRIBUTION.md) | What is published, and where |
| [FORKING.md](docs/FORKING.md) | Making a dub in another language |

**Building from source** needs Windows, [MSYS2](https://www.msys2.org/) with `mingw-w64-x86_64-gcc` and `mingw-w64-x86_64-opus`, Python 3.9+ and ffmpeg, plus your own copy of the game (read only):

```powershell
pip install -r requirements.txt
powershell -ExecutionPolicy Bypass -File dll\build.ps1
python -I tools\build_scene.py scenes\ch01-cs01\scene.json --game "<game folder>"
powershell -ExecutionPolicy Bypass -File dll\build.ps1 -Test
```

**Contributing.** This is the reference French dub, curated by the project team: fixes (code, installer, docs) are welcome; new scenes or other languages belong in forks ([FORKING.md](docs/FORKING.md)).

</details>

**License.** French Touch, Copyright (C) 2026 Frenchie. Code under the [GNU GPL v3.0](LICENSE). Voice recordings belong to their performers, are not covered by that license, and are only distributed inside release patches with their permission. Cast and third-party tools: [CREDITS.md](CREDITS.md). Unofficial fan project, not affiliated with or endorsed by Rockstar Games or Take-Two Interactive.
