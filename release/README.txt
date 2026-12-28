French Touch {VERSION} - fan-made French dub for GTA VI
=======================================================

Replaces the English voices of some scenes with a French dub recorded by voice actors.
No game file is modified: the mod changes the audio and subtitles while the game reads them.
Scenes that are not dubbed yet stay in English.

Dubbed in this version:
  - first in-engine cutscene, whole
  - the parole interview, before and after the robbery
  - in the fishing mission, the end of the boat conversation and the scene with the gun
  - after the fishing mission, Brian joins Jason on the roof
  all with French subtitles matching the dub

Game version: Xbox Series build v1.0.2.1, run on PC with a runner that loads native
mods from a "mods" folder (VODKA, LarpCity, Tequila, Mandy, vodka-continued and most
others; the list is in docs/RUNNERS.md on GitHub). On any other game version the mod
turns itself off and the game stays in English.

Install
-------
1. Extract the whole zip anywhere.
2. Double-click install.cmd and, in the window that opens, choose your runner's
   folder (where its .exe is) or its mods folder. The installer remembers it:
   to update, run the new install.cmd and press Enter.
   (Or copy the "mods" folder of this zip into your runner's folder by hand.
    MiniXS keeps its mods in %LOCALAPPDATA%\larp\mods: choose that folder.)
3. Start the game as usual. If your launcher has a Mods page, check that
   french-touch is enabled.

The dub follows the story from the start. To hear it, start a new game:
move the data\7952987A\saves folder of your runner (for example
vodka\data\7952987A\saves) somewhere safe, start the game, and enjoy.
Put the folder back afterwards to get your progress back.

Uninstall: double-click uninstall.cmd, or delete mods\french-touch.dll and the
mods\french-touch folder.

Troubleshooting
---------------
The mod writes mods\french-touch.log. Attach it to any bug report (GitHub Issues).
  "ready (original and result verified ...)"  the mod recognised your game files
  "original CRC mismatch"   different game version, the mod stays inactive
  "overlaps ... skipped"    two versions of the mod files are mixed: reinstall
  "already modified ... skipped"   another mod hooks file reads (e.g. iospy)

Unofficial fan project, not affiliated with or endorsed by Rockstar Games or
Take-Two Interactive. It contains no game files.

-------------------------------------------------------
Français
-------------------------------------------------------

Remplace les voix anglaises de certaines scènes par un doublage français enregistré
par des comédiens, avec des sous-titres adaptés. Aucun fichier du jeu n'est modifié. Les scènes pas encore doublées
restent en anglais.

Installation : extrais tout le zip, double-clique sur install.cmd et, dans la
fenêtre qui s'ouvre, choisis le dossier de ton runner (celui de son .exe) ou son
dossier mods. L'installateur s'en souvient : pour une mise à jour, lance le nouvel
install.cmd et appuie sur Entrée. Lance ensuite le jeu comme d'habitude ; si ton
launcher a une page Mods, vérifie que french-touch est activé.

Le doublage suit l'histoire depuis le début. Pour l'entendre, commence
une nouvelle partie : déplace le dossier data\7952987A\saves de ton runner (par
exemple vodka\data\7952987A\saves) dans un endroit sûr, lance le jeu et profite.
Remets le dossier ensuite pour retrouver ta progression.

Désinstallation : uninstall.cmd, ou supprime mods\french-touch.dll et le dossier
mods\french-touch.

En cas de problème, joins mods\french-touch.log à ton signalement (GitHub Issues).
"ready" : le mod a reconnu ton jeu. "original CRC mismatch" : version du jeu non
prise en charge, le mod reste inactif.
