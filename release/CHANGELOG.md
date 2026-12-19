# Changelog

`scripts/package_release.ps1` copies the section of the version it packages into the release notes. Keep the heading format: `## <version> - <title>`.

## 0.6.2 - The rooftop

One new scene: after the first mission, Brian joins Jason on the roof. What each release contains: `docs/CONTENT.md`.

### State of the mod

The mod now has a Discord server: news, help and voice actor castings are there. Join us: https://discord.gg/5GrSkdyaMS

### What's new

- The rooftop scene after the fishing mission is dubbed, from Brian's arrival to the end, with French subtitles.

### Known issues

- Some parts of the dubbed scenes stay in English (the robbery between the two parts of the interview, the start of the boat conversation): they are not recorded yet.
- The last office line before the interview is cut short when the cutscene starts.

### En bref

Une nouvelle scène : après la première mission, Brian rejoint Jason sur le toit, en français avec ses sous-titres. Le mod a maintenant son serveur Discord : https://discord.gg/5GrSkdyaMS

## 0.6.1 - Office crash fix

Same scenes and subtitles as 0.6.0, without the crash some players had at the office scene before the parole interview. Thanks to @ChouneFox for the report and the log (#2). What each release contains: `docs/CONTENT.md`.

### State of the mod

No new scenes for the moment: I am looking for a good way to work with voice actors. The latest releases brought features of the mod itself, and on that side it is now as far as it can go. I am really excited about this project, and you can still reach me on Fluxer: `frenchievi#5813`. Thanks, everyone, for the support!

### What's new

- No more crash when reaching the office scene at the end of the intro (#2). The game can keep more than one copy of the index entry of the office lines. On some setups, 0.6.0 pointed only one of them to the French lines, then changed the other one while the game was using it. The mod now updates every copy when the game starts, and leaves alone a copy the game is already using: at worst, that line stays in English.

### Known issues

- The game cuts the last office line short when the cutscene starts, and the end of its last word is heard again at the start of the cutscene.
- The robbery between the two parts of the interview, and the start of the boat conversation, stay in English: they are not recorded yet.
- Tested in game on VODKA (and 0.6.0 on LarpCity). On Linux (Proton) and MiniXS, reports are welcome.
- The larp forks (such as larp-amd) use the same mod loader and should work, but are not tested yet.

### En bref

Même contenu que la 0.6.0, sans le plantage que certains avaient à la scène du bureau avant l'interview de libération conditionnelle. Merci à ChouneFox pour le signalement et le log (#2). Pas de nouvelles scènes pour l'instant : je cherche une bonne façon de travailler avec des comédiens.

## 0.6.0 - The office lines

Same scenes and subtitles as 0.5.0, with the lines spoken in the office before the parole interview now in French too. What each release contains: `docs/CONTENT.md`.

### What's new

- The five lines in the office before the parole interview are dubbed. The game plays them apart from the cutscene, from a bank of single lines, and the French ones are longer than the English: the mod now gives such a bank the room it needs, at the game's own sound quality.
- The installer accepts the `mods` folder of any runner it does not find by itself.
- For contributors and forks: `tools/rebuild_speech.py` dubs lines played from speech banks (`"lines"` in `scene.json`), and the mod handles hundreds of them without using more memory or time per read.

### Known issues

- The game cuts the last office line short when the cutscene starts, and the end of its last word is heard again at the start of the cutscene.
- The robbery between the two parts of the interview, and the start of the boat conversation, stay in English: they are not recorded yet.
- Tested in game on VODKA and LarpCity. On MiniXS, reports are welcome.
- The larp forks (such as larp-amd) use the same mod loader and should work, but are not tested yet.

### En bref

Mêmes scènes et mêmes sous-titres que la 0.5.0, avec en plus les cinq répliques du bureau avant l'interview de libération conditionnelle, maintenant en français. L'installateur accepte le dossier `mods` de n'importe quel runner.

## 0.5.0 - Cleaner sound

Same scenes and subtitles as 0.4.0, with their sound redone. What each release contains: `docs/CONTENT.md`.

### What's new

- The reverb of the French voice keeps the sound effects and ambience the game plays on the same tracks. In 0.4.0 most of them were lost along with the English echo, above all in the scene with the gun.
- No more loud burst about two minutes into the first cutscene.
- For contributors and forks: the tools check each scene's sound when they build it, align recordings on their own (quiet takes included), and `tools/find_bank.py` finds which part of the game a recording goes with, without an in-game capture.

### Known issues

- The robbery between the two parts of the interview, and the start of the boat conversation, stay in English: they are not recorded yet.
- Tested in game on VODKA. On LarpCity and MiniXS, reports are welcome.
- The larp forks (such as larp-amd) use the same mod loader and should work, but are not tested yet.

### En bref

Mêmes scènes et mêmes sous-titres que la 0.4.0, avec un son refait. La réverbération de la voix française garde les bruitages et l'ambiance que le jeu joue sur les mêmes pistes ; en 0.4.0, une bonne partie disparaissait avec l'écho anglais, surtout dans la scène du pistolet. Le pic de volume vers deux minutes dans la première cinématique a disparu.

## 0.4.0 - The parole interview and the fishing trip

Three more scenes of chapter 1 are dubbed, with their subtitles. What each release contains: `docs/CONTENT.md`.

### What's new

- The parole interview is dubbed, before and after the robbery.
- In the fishing mission, the end of the boat conversation and the scene with the gun are dubbed.
- Cleaner sound: the echo of the English voice no longer lingers under the French one, in the first cutscene too.
- For contributors and forks: `devtools/natspy` logs the calls the mission scripts make to the game, and `docs/CAPTURE.md` explains how a scripted conversation is found and dubbed like a cutscene.

### Known issues

- The robbery between the two parts of the interview, and the start of the boat conversation, stay in English: they are not recorded yet.
- Tested in game on VODKA. On LarpCity and MiniXS, reports are welcome.
- The larp forks (such as larp-amd) use the same mod loader and should work, but are not tested yet.

### En bref

L'entretien de mise à l'épreuve est doublé, avant et après le braquage, ainsi que la fin de la conversation en bateau et la scène du pistolet de la mission de pêche, avec leurs sous-titres. L'écho de la voix anglaise ne traîne plus sous la voix française, y compris dans la première cinématique. Le braquage et le début de la conversation en bateau restent en anglais pour l'instant.

## 0.3.0 - The whole first cutscene in French

The first cutscene is now dubbed to its end, with its subtitles. What each release contains: `docs/CONTENT.md`.

### What's new

- The second part of the first cutscene is dubbed, with subtitles written for the dub.
- Subtitles are now served by the mod from a text file (`mods\french-touch\ch01-cs01-text.ftt`) instead of being written into the game's archive. Lines have no length limit any more, so none had to be shortened. The installer removes the old subtitle patch.
- Clearer voice where a French line falls on a quiet moment of the English track, where the game leaves very little room for sound: no more crackle there.
- Fixed a few milliseconds of glitch at two points of the cutscene, where the game chains two blocks of sound.
- For contributors and forks: with an empty file `mods\french-touch\textlog.on`, the log lists the code and text of every line the game shows (see `docs/SUBTITLES.md`).

### Known issues

- One short line in the middle of the cutscene stays in English: it is not in the recording.
- The new subtitle system is tested in game on VODKA. On LarpCity and MiniXS, reports are welcome.
- The larp forks (such as larp-amd) use the same mod loader and should work, but are not tested yet.

### En bref

Toute la première cinématique est doublée, avec ses sous-titres. Les sous-titres sont maintenant fournis par le mod depuis un fichier texte : plus de limite de longueur, aucune réplique n'a dû être raccourcie. La voix est plus propre là où une réplique française tombe sur un silence de la version anglaise, et un petit raté du son à deux endroits de la cinématique est corrigé.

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
