<p align="center"><img src="src/resources/icons/sectorrig.png" width="128" alt="SectorRig"></p>

# SectorRig

**A free musical Swiss army knife: choose your instrument, choose its sound, loop it, record it, mix it.**
Windows, Linux and macOS. By **Luigi LAPLACE**. *[Version française plus bas](#français).*

SectorRig is a fork of [Ritournelle](https://github.com/Luigi084/Ritournelle), the free looper for Arturia
keyboards. It keeps its sounds, loops, projects and exports, and is to add what is played through an audio
interface: guitar, bass and voice.

## Status: alpha 0.00 — the base

Today SectorRig does what Ritournelle 1.0 does, and nothing more yet: keyboards, SoundFont and SFZ sounds, drum pads,
MIDI loops, export to FLAC, Ogg Opus and MP3, scores, nine languages. It opens Ritournelle's projects (`.rit`)
and saves its own (`.srig`). Both programs can be installed side by side.

## Plan

| Version | Content |
|---|---|
| alpha 0.01 | Audio input (guitar, bass), tuner, NAM amp models, cabinets, recording to FLAC |
| alpha 0.02 | Audio loops together with the MIDI loops |
| alpha 0.03 | Timeline: place, cut and fade the tracks |
| alpha 0.04 | Voice, mixer, effects |
| alpha 0.05 | Master: EQ, compressor, limiter, loudness (LUFS) |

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

**État : alpha 0.00, la base.** SectorRig fait aujourd'hui ce que fait Ritournelle 1.0, et rien de plus pour
l'instant. Il ouvre les projets de Ritournelle (`.rit`) et enregistre les siens (`.srig`). Les deux logiciels
peuvent être installés côte à côte. Le plan des versions est dans le tableau ci-dessus.

**Licence** : GNU GPL version 3 ou ultérieure, comme Ritournelle.
