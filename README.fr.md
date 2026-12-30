# ReShadows : Tenchu, Shadow Assassins sur votre PC

[English](README.md) · **Français** · [Deutsch](README.de.md) · [Español](README.es.md) · [Italiano](README.it.md)

[![Support on Ko-fi](https://img.shields.io/badge/Ko--fi-support%20the%20project-FF5E5B?logo=ko-fi&logoColor=white)](https://ko-fi.com/gomualbe)
[![Latest release](https://img.shields.io/github/v/release/gomualbe/reshadows?include_prereleases&label=download)](https://github.com/gomualbe/reshadows/releases)

**ReShadows** fait tourner **Tenchu: Shadow Assassins** (PSP, Europe) en natif sur Steam Deck, Linux, Windows et Mac. C'est
une recompilation statique : le code du jeu est traduit en C et compilé sur votre ordinateur, pas émulé.
Prenez votre propre copie du jeu, ouvrez le lanceur et jouez.

> **Le projet vous plaît ?** Il est gratuit et fait sur mon temps libre. Un café sur
> [Ko-fi](https://ko-fi.com/gomualbe) permet de le poursuivre. Merci à [celles et ceux qui nous soutiennent](SUPPORTERS.md)!

> **Statut : travail en cours.** La première mission a été jouée du début à la fin sur Steam Deck et
> Windows, et la sauvegarde fonctionne. Les autres missions n'ont pas encore été vérifiées, il peut donc y avoir des bugs.

## Ce que vous obtenez

- **Une seule fenêtre** : un lanceur en plein écran qui démarre le jeu dans la même fenêtre.
- **N'importe quelle manette**, avec chaque bouton remappable, boutons arrière du Steam Deck (L4, L5, R4, R5) inclus.
- **Des icônes de boutons adaptées à votre manette** : Xbox, PlayStation, Nintendo, Steam Deck ou clavier.
- **De la 3D plus nette** : résolution interne supérieure et écran large (16:9, 21:9) avec le rendu GPU.
- **Le lanceur fonctionne avec tout** : manette, clavier, souris, trackpad et tactile.
- **Cinq langues**, pour le lanceur et le jeu : anglais, français, allemand, espagnol, italien.

Il vous faut votre propre dump de l'UMD **européenne** (**ULES01237**) au format `.iso`, `.cso`, `.zso` ou `.chd`. Aucune autre
région ne fonctionne. Les paquets ne contiennent aucune donnée du jeu ni aucun code du jeu : le lanceur crée ce code à partir de votre copie, une seule fois. Cela
prend moins d'une minute sur un PC rapide et plus longtemps sur un Steam Deck, et à nouveau après certaines mises à jour.

## Joueurs

### Steam Deck et Linux

1. Téléchargez `ReShadows-v<version>-Linux-x64.AppImage` et rendez-le exécutable (Propriétés > Permissions).
2. Ouvrez-le. Sur Steam Deck, vous pouvez l'ajouter à Steam comme jeu hors Steam.
3. Choisissez **Jouer** et sélectionnez votre copie. La première fois, les fichiers du jeu en sont extraits.

L'AppImage nécessite glibc 2.38 ou ultérieur (SteamOS 3.7, Ubuntu 24.04, ou plus récent).

### Windows

1. Téléchargez `ReShadows-v<version>-Windows-x64.zip` et décompressez-le là où vous avez les droits d'écriture.
2. Ouvrez `reshadows.exe`.
3. Choisissez **Jouer** et sélectionnez votre copie.

### macOS

Pour les Mac avec puce Apple (M1 ou ultérieur), macOS 11 ou ultérieur.

1. Téléchargez `ReShadows-v<version>-macOS-arm64.zip`, décompressez-le et déplacez **ReShadows** dans Applications.
2. Ouvrez-la. L'app n'est pas notarisée par Apple, donc macOS la bloque la première fois : ouvrez Réglages Système > Confidentialité et
   Sécurité, cliquez sur **Ouvrir quand même** à côté de ReShadows, puis confirmez.
3. Choisissez **Jouer** et sélectionnez votre copie.

Sur Mac, seul le début de la mission 1 a été testé pour l'instant.

### RecompLauncher

ReShadows peut aussi être installé depuis [RecompLauncher](https://recomplauncher.com) : chaque paquet contient
`recomplauncher.json`. RecompLauncher vérifie votre copie, configure le jeu et sauvegarde vos parties. « Jouer » lance le jeu directement, et
les réglages se trouvent sur la page du jeu. Après une mise à jour, l'installation n'a plus besoin de votre copie.

### Aide

Les commandes, les dossiers de données et le dépannage sont dans [packaging/README.txt](packaging/README.txt), également inclus dans chaque
paquet.

## Versions

| Version | Nouveautés |
|---------|------------|
| **v0.1.3** | Les copies compressées fonctionnent aussi : `.chd`, `.cso` et `.zso`, en plus de `.iso`. |
| v0.1.2 | Le lanceur permet de soutenir le projet : un encadré Ko-fi avec un QR code. README en cinq langues. |
| v0.1.1 | RecompLauncher : « Jouer » lance le jeu directement, réglages sur la page du jeu, mises à jour sans le `.iso`. |
| v0.1.0 | Première version publique : mission 1 jouable du début à la fin. |

Tous les téléchargements : https://github.com/gomualbe/reshadows/releases

## Crédits

- [psprecomp](https://github.com/sp00nznet/psprecomp) (MIT), de sp00nznet et ses
  [contributeurs](third_party/psprecomp/CONTRIBUTORS.md) : le recompilateur statique et le runtime PSP.
- [SDL](https://libsdl.org), [stb_truetype](https://github.com/nothings/stb), [Inter](https://rsms.me/inter/) et
  [FFmpeg](https://ffmpeg.org).

Licence : [MIT](LICENSE). Licences tierces : [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Tenchu est une
marque déposée de ses propriétaires ; ce projet n'est ni affilié à eux ni approuvé par eux.
