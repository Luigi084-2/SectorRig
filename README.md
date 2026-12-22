<p align="center"><img src="docs/images/logo.png" width="460" alt="SectorRig"></p>

# SectorRig

**A free musical Swiss army knife: choose your instrument, choose its sound, loop it, record it, mix it.**
Windows, Linux and macOS. By **Luigi LAPLACE**. *[Version française plus bas](#français).*

SectorRig is a fork of [Ritournelle](https://github.com/Luigi084/Ritournelle), the free looper for Arturia
keyboards. It keeps its sounds, loops, projects and exports, and is to add what is played through an audio
interface: guitar, bass and voice.

![Two amplifiers side by side](docs/images/en-dual.png)

## Download: beta 0.1

From the [latest release](https://github.com/Luigi084-2/SectorRig/releases/latest):

- **Windows 10/11 (64-bit)**: `SectorRig-Setup-beta-0.1.exe`, or the portable zip
- **Linux** (distributions of 2024 and later, x86_64): the `.AppImage`; make it executable, then run it
- **macOS 14.4+** (Apple Silicon and Intel): the `.dmg`; not notarised, so the first time open it from *System
  Settings > Privacy & Security > Open Anyway*, and allow the microphone for the guitar

A beta: the amplifiers have been measured and tested with a synthetic guitar. Tell us how yours sounds.

## What it does

**Guitar and bass**

- **15 amplifiers**, from clean American to modern high gain, two of them for bass, with up to 9 knobs: gain,
  bass, middle, treble, presence, resonance, master, sag, level. The tone controls are computed from the circuit.
- **11 cabinets** with the position and distance of the microphone.
- **21 pedals**: gate, compressor, boost, six drives and fuzzes, EQ, wah, octaver, chorus, flanger, phaser,
  vibrato, tremolo, digital and tape echo, spring and hall reverb, and a mixer to join two ways.
- **Real cables**: pull one from jack to jack, send the guitar to two amplifiers, drop a pedal on a cable to put it in.
- **Real amplifiers** too: [Neural Amp Modeler](https://www.neuralampmodeler.com/) captures (`.nam`) and impulse
  responses of cabinets (`.wav`).
- Tuner, 12 presets and your own, recording to 24-bit FLAC with the guitar alone in a second file.

The amplifiers are simplified models inspired by families of amplifiers, under names of our own: they are not
measurements of a given one. For that, load a NAM capture.

![A lead sound](docs/images/en-lead.png)

**Keyboards**: everything Ritournelle 1.0 does (Arturia keyboards, 300 sounds, SFZ, drum pads, MIDI loops, scores,
export to FLAC, Ogg Opus and MP3). SectorRig opens Ritournelle's projects (`.rit`) and saves its own (`.srig`).

![The sounds and the loop](docs/images/en-keys.png)

**Known limits**: no ASIO on Windows yet (WASAPI, exclusive mode recommended); the loop records keys, not yet the
guitar.

## Plan

| Version | Content |
|---|---|
| **beta 0.1** | Audio input (guitar, bass), tuner, amplifiers, pedals, NAM captures, cabinets, recording to FLAC |
| beta 0.2 | Audio loops together with the MIDI loops |
| beta 0.3 | Timeline: place, cut and fade the tracks |
| beta 0.4 | Voice, mixer, effects |
| beta 0.5 | Master: EQ, compressor, limiter, loudness (LUFS) |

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

**Un couteau suisse musical libre : choisissez votre instrument, choisissez son son, bouclez, enregistrez, mixez.**

SectorRig est un fork de [Ritournelle](https://github.com/Luigi084/Ritournelle), le looper libre pour claviers
Arturia. Il en garde les sons, les boucles, les projets et les exports, et doit y ajouter ce qui se joue par une
interface audio : guitare, basse et chant.

![Deux amplis côte à côte](docs/images/fr-dual.png)

**Bêta 0.1**, à télécharger sur la [page des versions](https://github.com/Luigi084-2/SectorRig/releases/latest). L'onglet **Guitare / basse** offre 15 amplis, 11 baffles et 21 pédales à câbler
soi-même, les captures NAM et les réponses impulsionnelles, un accordeur, 12 presets et l'enregistrement en FLAC
24 bits (le son du rack et la guitare seule). Les amplis sont des modèles simplifiés, inspirés de familles d'amplis.

![Un son solo](docs/images/fr-lead.png)

Côté clavier, SectorRig fait tout ce que fait Ritournelle 1.0. Il ouvre les projets de Ritournelle (`.rit`) et enregistre les siens (`.srig`). Les deux logiciels
peuvent être installés côte à côte. Le plan des versions est dans le tableau ci-dessus.

**Licence** : GNU GPL version 3 ou ultérieure, comme Ritournelle.
