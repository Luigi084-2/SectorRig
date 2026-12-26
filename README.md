<p align="center"><img src="docs/images/logo.png" width="460" alt="SectorRig"></p>

# SectorRig

**A free musical Swiss army knife: choose your instrument, choose its sound, record it, arrange it, mix it, master it.**
By **Luigi LAPLACE**. *[Version française plus bas](#français).*

## Download: beta 0.10

| Windows 10 / 11 | Linux x86_64 | macOS 14.4+ |
|:---:|:---:|:---:|
| **[⬇ Installer (.exe)](https://github.com/Luigi084-2/SectorRig/releases/latest/download/SectorRig-Setup-beta-0.10.exe)**<br>[portable zip](https://github.com/Luigi084-2/SectorRig/releases/latest/download/SectorRig-beta-0.10-portable.zip) | **[⬇ AppImage](https://github.com/Luigi084-2/SectorRig/releases/latest/download/SectorRig-beta-0.10-x86_64.AppImage)**<br>2024 distributions and later | **[⬇ .dmg on the release page](https://github.com/Luigi084-2/SectorRig/releases/latest)**<br>added there once its build is done; an Intel one also runs on Apple Silicon (Rosetta 2) |

[All versions and what changed](https://github.com/Luigi084-2/SectorRig/releases) · Linux: make the file executable, then run it · macOS: not notarised, so the first
time open it from *System Settings > Privacy & Security > Open Anyway*, and allow the microphone

![The home screen: choose your instrument](docs/images/en-home.png)

## What it does

The home screen is a ring of cards in 3D: ◀ ▶ or the mouse wheel to choose, Enter to go in. Each instrument has its own
page, with only the equipment made for it.

**Guitar**: 13 amplifiers from clean American to modern high gain, 8 cabinets with a microphone to move, 21 pedals.
**Bass**: 5 amplifiers, 5 cabinets and 13 pedals of its own, among them a drive that keeps the low end.
**Vocals**: 3 microphone preamps, pitch correction ("autotune", from discreet help to the robot voice), de-esser, compressor, doubler, plate and hall reverbs, echoes, radio.

![The guitar](docs/images/en-guitar.png)

- **Real cables**: pull one from jack to jack, send the guitar to two amplifiers, drop a pedal on a cable to put it in.
- **Real amplifiers** too: [Neural Amp Modeler](https://www.neuralampmodeler.com/) captures (`.nam`) and impulse
  responses of cabinets (`.wav`).
- **Tuner** for guitar (6, 7 or 8 strings) and bass (4, 5 or 6): standard, lower, drop and open tunings.
- **ASIO** on Windows: the shortest delay, through the driver of your sound card.
- 31 presets and your own. Recording to 24-bit FLAC, with the instrument alone in a second file.

**Mix**: effects on every track (a precise equalizer set on its curve over the live spectrum, compressor, reverb, echo, amplifiers...),
groups, and automation: any knob moves by itself along the song, drawn with the mouse or written by moving the fader while it
plays. Each track can be exported by itself, for another studio.

![The precise equalizer over the sound of a guitar](docs/images/en-eq.png)

**Takes**: everything recorded on the pages of the instruments is found again where it is mixed. Record a passage again
between two bars, take after take; choose the best of each with the mouse, joined without a click; nothing is lost. The delay
of the sound card can be measured, so that each take falls exactly on the tracks.

![The takes of a guitar, the best of each on the track](docs/images/en-takes.png)

**Loop**: at the foot of the guitar, bass and vocals pages, one loop for the three: a riff on the guitar, the bass over it,
then the voice, up to 12 layers. Free length or in bars with a count-in, start at the first note, undo, volume of each layer,
then to the arrangement. Keys R and Space, or the pedal and the Rec button of an Arturia keyboard. The delay of the sound
card is taken off: a layer falls where you heard it. It plays as one with the loop of the keyboard: same bars, same start, same stop.

![A loop with a guitar, a bass and a voice](docs/images/en-loop.png)

**Keyboard**: everything Ritournelle 1.0 does (Arturia keyboards, 300 sounds, SFZ, drum pads, MIDI loops, scores).

**Arrangements**: every recording comes here by itself, on its own track, and the tracks already there can play while you
record the next one. Move, cut, fade and duplicate the clips, bring in sound files, then mix: volume, pan, EQ,
compressor, reverb and echo for each track; EQ, compressor, limiter and loudness (LUFS) on the master. Export to FLAC,
WAV, MP3 or Opus, as mixed or at -14 or -9 LUFS.

![The arrangement and the mixing desk](docs/images/en-mix.png)

**Album**: put the mix of each project in the album (again after a change, it takes the place of the earlier one), or add
finished songs. Set their order, the silences, the fades, or let one begin over the end of another. One mastering for all:
precise equalizer, three-band compressor, stereo width, limiter on the true peak. The songs come to one loudness while the
quiet ones stay a little quieter, as much as you wish. Compare with *before* at the same loudness, or with a disc you like,
its curve drawn over yours. Then everything to give out in one go: a file a song for the platforms (24 or 16 bits, or FLAC
with titles and cover), an image of the CD with its CUE sheet, MP3 files, and a report of the loudness really measured.

![The album and its mastering](docs/images/en-album.png)

**Vinyl**: your records turned into files. Record a side; its songs are found by the silences between them, their edges can be
dragged, and the list of titles is pasted from any page. Clicks are redrawn from the music around them, the rest of the sound
stays as it came; the rumble under 20 Hz goes. The recording itself is never changed. Then a FLAC or MP3 file a song, with
titles and sleeve. The turntable needs a phono preamplifier before the sound card.

![A vinyl record](docs/images/en-vinyl.png)

The amplifiers are simplified models inspired by families of amplifiers, under names of our own: they are not
measurements of a given one. For that, load a NAM capture.

**Known limits**: live pitch correction holds the voice back by 15 to 36 ms, depending on its range. The home screen uses OpenGL 2; without it, the same cards are shown as
pictures.

SectorRig is a fork of [Ritournelle](https://github.com/Luigi084/Ritournelle), the free looper for Arturia keyboards: it opens
its projects (`.rit`) and saves its own (`.srig`).

![The tuner](docs/images/en-tuner.png)

ASIO is a trademark and software of Steinberg Media Technologies GmbH.

## Plan

| Version | Content |
|---|---|
| beta 0.1 | Audio input, amplifiers, pedals, NAM captures, recording |
| beta 0.2 | Home screen in 3D, a page for each instrument, vocals, arrangements, mixing desk, master |
| beta 0.3 | ASIO on Windows, pitch correction, tuner |
| beta 0.4 | Loops with the guitar, the bass and the voice |
| beta 0.5 | Takes: the best of each, passages again, timing measured |
| beta 0.6 | Mixing: automation, precise equalizer, effects on the tracks, groups |
| beta 0.7 | The album: order, one loudness, mastering, files for streaming and CD |
| beta 0.8 | The keyboard's loop and the instruments' loop as one; a Mac image without waiting for both kinds of Mac |
| beta 0.9 | A count-in before recording; automation that moves with its clip |
| **beta 0.10** | Vinyl: a side recorded, cut in songs, cleaned, written with its titles |
| Next | Towards 1.0: what you report, finishing touches |

## Build

- **Fedora**: `sudo dnf install cmake ninja-build gcc-c++ qt6-qtbase-devel alsa-lib-devel fluidsynth-devel libsndfile-devel zlib-ng-compat-devel pkgconf python3` then `./build_linux.sh`
- **Ubuntu / Debian**: `sudo apt install cmake ninja-build g++ qt6-base-dev libasound2-dev libfluidsynth-dev libsndfile1-dev zlib1g-dev pkg-config python3` then `./build_linux.sh`
- **macOS**: vcpkg, then `VCPKG_ROOT=~/vcpkg ./build_macos.sh`
- **Windows**: Visual Studio 2022 and vcpkg, then `build_windows.bat`

Architecture: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md). Publishing: [docs/PUBLIER.md](docs/PUBLIER.md).

## Licence

GNU GPL version 3 or later, like Ritournelle. Third-party software: [THIRD_PARTY.md](THIRD_PARTY.md).
MiniLab, KeyLab and Arturia are trademarks of Arturia; SectorRig is not affiliated with Arturia.

---

## Français

**Un couteau suisse musical libre : choisissez votre instrument, son son, enregistrez, arrangez, mixez, masterisez.**

### Télécharger la bêta 0.10

| Windows 10 / 11 | Linux x86_64 | macOS 14.4+ |
|:---:|:---:|:---:|
| **[⬇ Installateur (.exe)](https://github.com/Luigi084-2/SectorRig/releases/latest/download/SectorRig-Setup-beta-0.10.exe)**<br>[zip portable](https://github.com/Luigi084-2/SectorRig/releases/latest/download/SectorRig-beta-0.10-portable.zip) | **[⬇ AppImage](https://github.com/Luigi084-2/SectorRig/releases/latest/download/SectorRig-beta-0.10-x86_64.AppImage)**<br>distributions de 2024 et après | **[⬇ .dmg sur la page de la version](https://github.com/Luigi084-2/SectorRig/releases/latest)**<br>ajouté dès que sa compilation est finie ; une version Intel marche aussi sur Apple Silicon (Rosetta 2) |

[Toutes les versions et leurs nouveautés](https://github.com/Luigi084-2/SectorRig/releases) · Linux : rendez le fichier exécutable, puis lancez-le · macOS : application
non notariée, à ouvrir la première fois par *Réglages Système > Confidentialité et sécurité > Ouvrir quand même*

![L'accueil : vous jouez de quoi ?](docs/images/fr-home.png)

L'accueil est un carrousel de cartes en 3D : ◀ ▶ ou la molette pour choisir, Entrée pour entrer. Chaque instrument a sa
page, avec seulement le matériel fait pour lui.

- **Guitare** : 13 amplis, 8 baffles avec micro à placer, 21 pédales, à câbler soi-même.
- **Basse** : ses 5 amplis, 5 baffles et 13 pédales, dont une saturation qui garde le grave.
- **Accordeur** : guitare 6, 7 ou 8 cordes, basse 4, 5 ou 6 ; accordage standard, plus grave, drops et open.
- **Chant** : correction de justesse (« autotune »), 3 préamplis micro, dé-esseur, compresseur, doubleur, réverbes, échos, effet radio.
- **Mixage** : effets sur chaque piste (égaliseur précis réglé sur sa courbe, par-dessus le spectre en direct, compresseur,
  réverbe, écho, amplis...), groupes de pistes, et automation : n'importe quel bouton bouge tout seul le long du morceau, tracé
  à la souris ou écrit en bougeant le fader pendant la lecture. Chaque piste s'exporte aussi séparément.
- **Prises** : tout ce qui est enregistré sur les pages des instruments se retrouve au mixage. Refaire un passage entre deux
  mesures, prise après prise ; choisir le meilleur de chacune à la souris, raccords sans clic ; rien n'est perdu. Le retard de
  la carte son se mesure, pour que chaque prise tombe exactement sur les pistes.
- **Boucle** : une seule pour la guitare, la basse et le chant, jusqu'à 12 couches. Longueur libre ou en mesures avec
  décompte, départ à la première note, annulation, volume de chaque couche, envoi dans l'arrangement. Touches R et Espace, ou
  la pédale et le bouton Rec d'un clavier Arturia. Elle marche avec celle du clavier : mêmes mesures, départ et arrêt communs.
- **Clavier** : tout ce que fait Ritournelle 1.0 (sons, boucles, partitions, claviers Arturia).
- **Arrangements** : chaque enregistrement y arrive tout seul sur sa piste. On déplace, coupe, fond et duplique les
  blocs, puis on mixe (volume, panoramique, égaliseur, compresseur, réverbe, écho) et on finit au master (égaliseur,
  compresseur, limiteur, LUFS). Export en FLAC, WAV, MP3 ou Opus.

- **Album** : mettez-y le mixage de chaque projet (à nouveau après une retouche, il remplace le précédent) ou des morceaux
  terminés. Ordre, silences, fondus, enchaînements. Un mastering pour tous : égaliseur précis, compresseur trois bandes,
  largeur stéréo, limiteur sur la crête réelle. Les morceaux arrivent au même volume, les titres calmes restant un peu plus
  calmes, à votre goût. Comparaison avec *avant* à volume égal, ou avec un disque que vous aimez, sa courbe par-dessus la
  vôtre. Puis tout sort en une fois : un fichier par morceau pour les plateformes, l'image du CD et sa feuille CUE, des MP3,
  et un rapport du volume réellement mesuré.

- **Vinyles** : vos disques mis en fichiers. On enregistre une face ; les morceaux sont trouvés grâce aux silences, leurs bords
  se tirent à la souris, et la liste des titres se colle depuis n'importe quelle page. Les clics sont redessinés d'après la
  musique autour, le reste du son n'est pas touché ; le grondement sous 20 Hz est retiré. L'enregistrement d'origine n'est
  jamais modifié. Puis un fichier FLAC ou MP3 par morceau, avec titres et pochette. Il faut un préampli phono entre la platine
  et la carte son.

![Un vinyle](docs/images/fr-vinyl.png)
![L'album et son mastering](docs/images/fr-album.png)
![L'égaliseur précis](docs/images/fr-eq.png)
![Les prises](docs/images/fr-takes.png)
![La boucle](docs/images/fr-loop.png)
![Le chant](docs/images/fr-vocals.png)
![L'arrangement et la table de mixage](docs/images/fr-mix.png)

- **ASIO** sous Windows, par le pilote de votre carte son.

**Limites connues** : en direct, la correction de justesse retarde la voix de 15 à 36 ms selon sa tessiture.

SectorRig est un fork de [Ritournelle](https://github.com/Luigi084/Ritournelle), le looper libre pour claviers Arturia : il
ouvre ses projets (`.rit`) et enregistre les siens (`.srig`). Les deux logiciels peuvent être installés côte à côte.

**Licence** : GNU GPL version 3 ou ultérieure, comme Ritournelle. ASIO est une marque et un logiciel de Steinberg Media
Technologies GmbH.
