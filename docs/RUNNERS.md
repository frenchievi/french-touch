# Runners

The mod needs a runner that loads native `.dll` mods from a `mods` folder into the game process, and that reads the game's archives as ordinary files (the DLL changes those reads on the fly). Runners from the larp/LarpCity and VODKA family all do it the same way, so a runner built on them is expected to work even if nobody tested it.

The lists below come from reading each runner's source code (December 28, 2026), for the most tested runners on PortWatch. Runners change every day: if yours is missing or behaves differently, tell us on Discord with `mods\french-touch.log`.

To install, run `install.cmd` and choose the runner's folder or its mods folder (column "Mods folder").

## Tested in game

| Runner | Mods folder |
|---|---|
| VODKA (also under Proton on Linux) | `mods` next to `vodka.exe` |
| LarpCity | `mods` in the Larp folder |
| MiniXS | `%LOCALAPPDATA%\larp\mods` |

## Same mod loading as VODKA and LarpCity: expected to work

| Runner | Mods folder | Note |
|---|---|---|
| Tequila | `mods` next to its exe | Its experimental native mode: see below |
| Darner (classic mode) | `mods` in its folder, or `%LOCALAPPDATA%\darner\mods` | Native mode is its default: see below |
| vodka-continued | `mods` next to its exe | |
| larp-more-better | `mods` in its folder, or `%LOCALAPPDATA%\larp\mods` | |
| Mandy | `mods` in its folder, or `%LOCALAPPDATA%\leonida\mods` | |
| Suspect (Classic engine) | the launcher's mods folder | |
| VCRR | `mods` in its folder, or `%LOCALAPPDATA%\vcrr\mods` | |
| yotikz | `mods` in its folder (above `bin`) | |
| DarlingLucia | `%LOCALAPPDATA%\DarlingLucia\Mods`, or `mods` in its folder | |
| kestrel-next (Classic) | `mods` in its folder | Start it with `start-kestrel-classic.cmd`: its default native mode loads no mods |
| Coroq | `%LOCALAPPDATA%\Coroq\mods` | Turn the mod on in the launcher's Mods tab |
| Kelvaroq | `%LOCALAPPDATA%\Kelvaroq\mods` | Turn the mod on in the launcher's Mods tab |
| Palmline | `mods` in its folder | Confirm `french-touch.dll` once in the launcher's Mods tab, again after each update |
| Revive | `mods` in its folder | Windows 10 or Wine only, see below |

## Native modes: should work, not tested yet

These run the game's own executable as a Windows program (Hustler/Darner native engine) instead of the larp engine. They load mods from the same folders and read the archives as ordinary files, so the mod should work, but nobody has heard it there yet. The ways they read (merged reads, sector-aligned reads on unbuffered handles, completion ports) are checked offline by `dll\build.ps1 -Test`.

Darner (its default mode), victory-bogdy, Suspect (Native engine), Clancy, Tequila (native mode).

## Not working

| Runner | Why |
|---|---|
| PengVIn | Native Linux program without Wine: it only loads Linux mods |
| kestrel-next (native mode, its default) | Loads no mods: use its Classic mode |
| victory-rx580 | Has no mods folder |
| Revive on Windows 11 | Reads the archives through IoRing, which the mod does not see: the subtitles change, the voices stay in English |

## Antivirus

Some antivirus products (ESET) hook the same Windows function as the mod. Versions after 0.6.2 chain on top of that hook; with 0.6.2 and earlier, the voices stay in English on those PCs.
