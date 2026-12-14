# Changelog

`scripts/package_release.ps1` copies the section of the version it packages into the release notes. Keep the heading format: `## <version> - <title>`.

## 0.2.1 - MiniXS support

Same dub and subtitles as 0.2.0. This version is about installing.

### What's new

- Tested in game on MiniXS, as well as VODKA and LarpCity.
- The installer finds MiniXS. MiniXS runs larp from `%LOCALAPPDATA%\larp`, so its mods go to `%LOCALAPPDATA%\larp\mods`, not next to the launcher. Picking the MiniXS folder, or pasting it, now installs there.
- The checksums are no longer inside the zip. They come as a file of their own attached to the release, `french-touch-0.2.1-SHA256SUMS.txt`, and at the bottom of this page.

### Known issues

- The rest of the first cutscene plays in English until it is recorded.
- The larp forks (such as larp-amd) use the same mod loader and should work, but are not tested yet; reports are welcome.

### En bref

Même doublage et mêmes sous-titres que la 0.2.0. Le mod est testé sur MiniXS, et l'installeur le trouve enfin : ses mods vont dans `%LOCALAPPDATA%\larp\mods`. Les sommes de contrôle ne sont plus dans le zip, elles sont dans un fichier à part joint à la release et en bas de cette page.

## 0.2.0 - The first cutscene in French

First public release. The opening of the first in-engine cutscene now plays in French, with subtitles written for the dub.

### Dubbed

| Scene | Part | Subtitles |
|---|---|---|
| First in-engine cutscene (`ch01-cs01`) | 0:00 to 1:48 | French, adapted to the dub |

### What's in it

- French voices recorded by voice actors, placed on the game's own voice track: the close sound effects, the music and the scene's reverb stay those of the game.
- Subtitles rewritten to follow what the French voices say, not the official translation.
- The mod changes the game's data as it is read: nothing on disk is modified, and memory use does not grow with the number of dubbed scenes.
- On any game build other than v1.0.2.1 the mod turns itself off and the game stays in English.

### Known issues

- The rest of the first cutscene plays in English until it is recorded.
- Tested in game on VODKA and LarpCity. The larp forks and MiniXS use the same mod loader and should work; reports are welcome.

### En bref

Première version publique : le début de la première cinématique (0:00 à 1:48) est doublé en français par des comédiens, avec des sous-titres adaptés au doublage. Le reste de la cinématique reste en anglais en attendant les enregistrements. Testé sur VODKA et LarpCity ; les forks de larp et MiniXS devraient fonctionner.
