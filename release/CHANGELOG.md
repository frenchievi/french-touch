# Changelog

`scripts/package_release.ps1` copies the section of the version it packages into the release notes. Keep the heading format: `## <version> - <title>`.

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
