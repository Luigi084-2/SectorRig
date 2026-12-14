<p align="center"><img src="src/resources/icons/ritournelle.png" width="128" alt="Ritournelle"></p>

# Ritournelle

**Free software for Arturia keyboards of every size — 25, 37, 49, 61 and 88 keys: play, loop and record — on
Windows, Linux and macOS.**
*[Version française plus bas](#français).*

**Download for Windows, Linux and macOS: <https://ritournelle.arden-hifi.fr/>** — by **Luigi LAPLACE**.

Ritournelle wants to use **100 % of your keyboard**: choose sounds from the keyboard itself, play them, loop
them, record in high quality (up to 24 bit / 192 kHz, FLAC and Ogg Opus), with the best free sound libraries.
A kind of GarageBand for your Arturia keyboard, open to everyone. The keyboard plugged in is found by itself and
drawn in the window as it is.

| Keyboard | Keys | Status |
|---|---|---|
| Arturia MiniLab 3 | 25 | used every day |
| Arturia MiniLab 37 | 37 | being tested (from Arturia's own scripts) |
| Arturia KeyLab Essential mk3 | 49, 61, 88 | being tested (checked against Arturia's own scripts) |
| Arturia KeyLab mk3 | 49, 61, 88 | being tested (checked against Arturia's own scripts) |

## Status: 1.0 — the first finished version

What works today:

- **sound**: plug the MiniLab 3, play. 274 sounds and 13 drum kits (the free *GeneralUser GS* bank, included),
  plus **20 synthesizer sounds of the 1980s** (*Ritournelle 80s*: analog brass, poly synth, pads, string machine,
  leads, basses, FM electric piano, FM bass, bells...), computed by Ritournelle itself, through the computer's
  default sound output;
- **main encoder**: turn it to change the sound, press it to jump to the next family (pianos, organs,
  guitars...); the name is shown on the MiniLab's display, and the window lists every sound by family;
- **pads, bank A**: drums (kick, snare, hi-hats, clap, toms, crash);
- **pads, bank B** (Shift + Pad 2): one pad per layer of the loop, in the colour of its track: press an empty pad
  to record, press again to keep, short press to mute or hear, hold 1.5 s to remove;
- **faders**: volume, reverb, chorus, drums; **knobs 1 and 2**: volume and pan of the keys; **knobs 3 to 8**:
  sound controls on any sound (brightness, resonance, attack, release, wah speed and depth), also as dials in the
  window, recorded in the loop; touch strips (pitch and vibrato) and the sustain pedal play too;
- **loop**: Shift + Pad 7 (Rec) arms it, the first note starts it, Rec again closes it; then each Rec records a
  new layer over it with the current sound (drums, bass, chords...); Shift + Pad 6 plays or stops, Shift + Pad 4
  undoes the last layer; up to 8 layers (also keys R, Space, Ctrl+Z);
- **loops in bars**: tempo (or tap tempo, Shift + Pad 8) and 1 to 8 bars; a bar of count-in, the loop closes by
  itself on time; metronome;
- **tracks**: one lane per layer with the instrument's name and its notes, the play head, the beats; each layer
  keeps the volume and pan it was recorded with (right click: Volume and pan...); its **blocks** can be copied
  (Ctrl+C / Ctrl+V), duplicated N times and dragged along the loop, snapping to the bars; double click to mute;
  stereo output meter;
- **recording to a file**: Record (Ctrl+R) takes everything played, keys, pads and loop; Export (Ctrl+E) writes it
  as **FLAC** (24 bits / 48 kHz by default, 16 or 24 bits from 44.1 to 192 kHz), **Ogg Opus** or **MP3** 320 kbit/s;
  the loop alone can be exported too, played as many times as wanted (once: a seamless loop);
- **scores**: public-domain pieces by level and genre, a whole free library received in one click (the Mutopia
  Project: hundreds of public-domain and Creative Commons pieces), and your own MIDI or MusicXML files (Import a
  piece or a whole folder, or drop them on the window; kept through updates, filed by genre from the folders'
  names), played with the sound of the keys or silently, shown as a score or as falling
  notes, the keys to play lit;
- **drum kits on the keys**: one drum per key; **cut** the start or the end of a layer; note names on the keys;
  same loudness for every key for beginners; the loop exported as a MIDI file;
- **projects**: everything (sounds, levels, controls, the loop with its blocks, the last recording) comes back
  at the next launch, even after the computer was switched off; projects can also be saved and opened as
  `.rit` files (Ctrl+S, Ctrl+O);
- the MiniLab 3 is found automatically and followed when it is plugged in or out, drawn live in the window;
- **MiniLab 37** (being tested; from Arturia's own scripts): found and drawn the same way, with its 37 keys and its
  pads in two rows; its Transport pads work the loop; DAW mode with Shift + the Prog pad;
- **KeyLab Essential mk3 and KeyLab mk3, 49, 61 or 88 keys** (being tested on the devices, see
  [docs/TEST-KEYLAB.md](docs/TEST-KEYLAB.md); every control number checked against Arturia's own DAW scripts):
  found the same way and drawn as they are, with all their keys, 9 knobs, 9 faders and their pads; faders 5 to 9
  set the volume of loop layers 1 to 5; Record, Play, Stop, Undo, Redo, Quantize, Metronome, Tap and Save do what
  they say, and their lamps follow (Play green while the loop runs, Record red while it records, Metro beating
  time); the buttons under the display, labelled on it, change the family and the drum kit. With several keyboards
  plugged in, Keyboard > Controller chooses (the MiniLab 3 by default);
- **the loop**: Undo and Redo of its layers, Quantize of the last one (pressed again: back as played), also in the
  Loop menu (Ctrl+Z; Ctrl+Y on Windows, Ctrl+Shift+Z elsewhere; Ctrl+U);
- **sound output and latency** (File menu): the output, the buffer (automatic by default), WASAPI exclusive mode on
  Windows, and the latency obtained, measured;
- **SFZ instruments** (File > SFZ instruments): sampled instruments of your own, added from their files or a
  whole folder, each one a sound of the list at the head of its family (guessed from its name, changeable),
  mixed with the General MIDI sounds, kept in projects and in exported recordings (played by
  [sfizz](https://github.com/sfztools/sfizz));
- **free SFZ instruments** (File > Free SFZ instruments): a library of 52 instruments (86 sounds) by Freepats,
  Karoryfer, the MTG, Salamander, VSCO 2 CE and others, sorted by family with their size, licence and credit; a
  light selection (354 MB) or everything (about 6 GB), or one by one; each one downloaded from its authors'
  repository, checked against the catalogue, and added to the list of sounds; removed as easily;
- **SFZ drum kits on the pads** (the library's kits, or any SFZ kit of the "Drum kit (pads)" family);
- **lists of sounds** (favourites, a song...): chosen above the sounds; while one is shown, the keyboard's encoder
  goes through its sounds only; **find a sound** by its number or name;
- **scores**: the space bar pauses and resumes the piece;
- MIDI diagnostic window, 9 languages, automatic updates.

Coming next (see [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)): the MiniLab 37 and the KeyLabs tried on the devices.

### The MiniLab 3 must be in DAW mode

Press **Shift + Pad 3** until the display shows **DAW** (the computer cannot switch the mode itself).
Ritournelle tells you when the keyboard is in another mode. The KeyLabs are put in their DAW program by Ritournelle
itself (if a KeyLab mk3 does not follow, choose DAW with its Prog button).

## Download

The simplest: **<https://ritournelle.arden-hifi.fr/>**. Or the
[latest release on GitHub](https://github.com/Luigi084/Ritournelle/releases/latest):

- **Windows 10/11 (64-bit)**: `Ritournelle-Setup-….exe`
- **Linux** (distributions of 2024 and later, x86_64): `Ritournelle-…-x86_64.AppImage` — make it executable, then run it
- **macOS 14.4+** (Apple Silicon and Intel): `Ritournelle-…-macos-universal.dmg` — the application is not notarised:
  the first time, open it from *System Settings > Privacy & Security > Open Anyway*

Ritournelle checks for updates at start-up (it can be turned off in the Help menu).

## Languages

English, Français, Deutsch, Español, Italiano, Português (Brasil), Русский, 简体中文, 日本語.
Your language is missing, or a translation could be better? See [docs/TRANSLATING.md](docs/TRANSLATING.md):
no programming needed.

## Build from source

- **Linux (Fedora)**: `sudo dnf install cmake ninja-build gcc-c++ qt6-qtbase-devel alsa-lib-devel fluidsynth-devel libsndfile-devel zlib-ng-compat-devel pkgconf python3` then `./build_linux.sh`
- **Linux (Ubuntu/Debian)**: `sudo apt install cmake ninja-build g++ qt6-base-dev libasound2-dev libfluidsynth-dev libsndfile1-dev zlib1g-dev pkg-config python3` then `./build_linux.sh`
- **macOS**: vcpkg, then `VCPKG_ROOT=~/vcpkg ./build_macos.sh`
- **Windows**: Visual Studio 2022 and vcpkg, then `build_windows.bat`

Packages (AppImage, installer, dmg) are made by GitHub Actions: see [docs/PUBLIER.md](docs/PUBLIER.md).

## Contributing

Bug reports (with the MIDI diagnostic file), translations, code, sound libraries: all welcome.
See [CONTRIBUTING.md](CONTRIBUTING.md).

## Licence

GNU GPL version 3 or later. Third-party software: [THIRD_PARTY.md](THIRD_PARTY.md).
MiniLab, KeyLab and Arturia are trademarks of Arturia; Ritournelle is not affiliated with Arturia.

---

## Français

**Logiciel libre pour les claviers Arturia de toutes tailles — 25, 37, 49, 61 et 88 touches : jouer, boucler,
enregistrer — sous Windows, Linux et macOS.**

**Téléchargement pour Windows, Linux et macOS : <https://ritournelle.arden-hifi.fr/>** — par **Luigi LAPLACE**.

Ritournelle veut exploiter **100 % de votre clavier** : choisir les sons depuis le clavier lui-même, les jouer, les
boucler, enregistrer en haute qualité (jusqu'à 24 bits / 192 kHz, FLAC et Ogg Opus), avec les meilleures banques
de sons libres. Une sorte de GarageBand pour votre clavier Arturia, ouvert à tous. Le clavier branché est reconnu
tout seul et dessiné dans la fenêtre tel qu'il est.

| Clavier | Touches | État |
|---|---|---|
| Arturia MiniLab 3 | 25 | utilisé tous les jours |
| Arturia MiniLab 37 | 37 | en test (d'après les scripts d'Arturia) |
| Arturia KeyLab Essential mk3 | 49, 61, 88 | en test (vérifié avec les scripts d'Arturia) |
| Arturia KeyLab mk3 | 49, 61, 88 | en test (vérifié avec les scripts d'Arturia) |

**État : 1.0 ; la MiniLab 37 (mode DAW : Shift + pad Prog) et les KeyLab Essential mk3 et KeyLab mk3 aussi, en 49, 61 ou 88 touches (en test, voir
[docs/TEST-KEYLAB.md](docs/TEST-KEYLAB.md)) : le clavier branché est reconnu et dessiné tel qu'il est ; Clavier >
Contrôleur choisit quand plusieurs sont branchés.** Branchez le MiniLab 3 et jouez : 274 sons et 13 kits de
batterie (la banque libre *GeneralUser GS*, fournie) et **20 sons de synthés des années 80** (*Ritournelle 80s* :
cuivres analogiques, poly synth, nappes, string machine, leads, basses, piano électrique FM, basse FM,
cloches…, calculés par Ritournelle elle-même) sur la sortie son par défaut de l'ordinateur. L'encodeur principal change
de son (tourner) ou de famille (appuyer), le nom s'affiche sur l'écran du MiniLab et la fenêtre liste tous les sons
par famille. Les pads de la banque A jouent la batterie ; ceux de la banque B (Shift + Pad 2) portent les couches
de la boucle, un pad par couche dans la couleur de sa piste (appuyer pour enregistrer, couper ou entendre,
maintenir pour effacer) ; les faders règlent volume, réverbération, chorus et batterie, les
encodeurs 1 et 2 le volume et le panoramique du clavier, les **encodeurs 3 à 8 les réglages du son** (brillance,
résonance, attaque, relâchement, vitesse et profondeur du wah, sur n'importe quel son, aussi en boutons dans la
fenêtre, enregistrés dans la boucle) ; bandes tactiles et pédale de sustain fonctionnent.
**Boucle** : Shift + Pad 7 (Rec) l'arme, la première note la démarre, Rec la referme ; chaque Rec suivant enregistre
une nouvelle couche par-dessus avec le son du moment (batterie, basse, accords…) ; Shift + Pad 6 lit ou arrête,
Shift + Pad 4 annule la dernière couche ; jusqu'à 8 couches, chacune entendue ou coupée depuis la fenêtre
(aussi touches R, Espace, Ctrl+Z). **En mesures** : tempo (ou tap tempo, Shift + Pad 8) et 1 à 8 mesures,
une mesure de décompte, la boucle se referme toute seule pile à la fin ; métronome. **Pistes** : une ligne
par couche avec le nom de l'instrument et ses notes, la barre de lecture ; chaque couche garde le volume et le
panoramique de son enregistrement (clic droit : Volume et panoramique...) ; ses **blocs** se copient
(Ctrl+C / Ctrl+V), se dupliquent N fois et se glissent le long de la boucle, calés sur les mesures ; double clic
pour couper ; vumètre stéréo. **Enregistrement** : Enregistrer (Ctrl+R) prend tout ce qui est joué, clavier, pads
et boucle ; Exporter (Ctrl+E) l'écrit en **FLAC** (24 bits / 48 kHz par défaut, 16 ou 24 bits de 44,1 à
192 kHz), **Ogg Opus** ou **MP3** 320 kbit/s ; la boucle seule s'exporte aussi, jouée autant de fois que voulu
(une fois : boucle sans blanc).
**Projets** : tout (sons, niveaux, réglages, la boucle et ses blocs, le dernier enregistrement) revient au
lancement suivant, même après avoir éteint l'ordinateur ; un projet se sauvegarde aussi et se rouvre en fichier
`.rit` (Ctrl+S, Ctrl+O). **Partitions** : des morceaux du domaine public par niveau et par genre, toute une bibliothèque libre
reçue en un clic (le projet Mutopia : des centaines de morceaux du domaine public et sous Creative Commons), et
vos fichiers MIDI ou MusicXML, un par un ou tout un dossier d'un coup (Importer, ou les déposer sur la fenêtre ;
rangés par genre d'après le nom des dossiers ; gardés après les mises à jour), joués avec le son du
clavier ou en silence, en partition ou en notes qui tombent, les touches à jouer allumées. **Batterie sur les
touches** (une percussion par touche), **découpe** du début ou de la fin d'une couche, nom des notes sur les
touches, même force pour toutes les touches pour les débutants, export de la boucle en MIDI.
Détection automatique, clavier dessiné en direct, diagnostic MIDI, 9 langues, mises à jour automatiques.
Sortie son et latence au choix
(menu Fichier : sortie, tampon, mode exclusif WASAPI, latence mesurée), boucle avec Annuler, Rétablir et
Quantifier, voyants et boutons sous l'écran des KeyLab. Instruments SFZ à soi (menu Fichier), rangés
dans leur famille et mêlés aux sons General MIDI, et une bibliothèque de 52 instruments SFZ libres installés en un
clic (menu Fichier : sélection légère de 354 Mo, ou tout, environ 6 Go), mis au niveau des autres sons. Listes de
sons (favoris, un morceau...) parcourues par l'encodeur du clavier, recherche d'un son par numéro ou nom, pause
des partitions avec la barre d'espace, kits de batterie SFZ sur les pads.

**Le MiniLab 3 doit être en mode DAW** : appuyez sur **Shift + Pad 3** jusqu'à ce que l'écran affiche **DAW**
(l'ordinateur ne peut pas changer le mode lui-même). Ritournelle vous prévient si ce n'est pas le cas. Les KeyLab,
eux, sont mis dans leur programme DAW par Ritournelle (si un KeyLab mk3 ne suit pas : DAW avec son bouton Prog).

**Téléchargement** : <https://ritournelle.arden-hifi.fr/>, ou la
[dernière version sur GitHub](https://github.com/Luigi084/Ritournelle/releases/latest) — installateur
Windows, AppImage Linux, image disque macOS universelle (non notarisée : première ouverture par *Réglages Système >
Confidentialité et sécurité > Ouvrir quand même*).

**Traduire** : voir [docs/TRANSLATING.md](docs/TRANSLATING.md), sans programmer. **Contribuer** :
[CONTRIBUTING.md](CONTRIBUTING.md). **Licence** : GNU GPL version 3 ou ultérieure.
