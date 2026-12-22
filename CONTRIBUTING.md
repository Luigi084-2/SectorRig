# Contributing / Contribuer

Everyone is welcome: musicians, translators, developers, sound designers.
Tout le monde est bienvenu : musiciens, traducteurs, développeurs, créateurs de sons.

## Report a problem / Signaler un problème

Open an [issue](https://github.com/Luigi084-2/SectorRig/issues) with:
- your system (Windows 11, Fedora 45, macOS 15...) and the version of SectorRig (Help > About);
- what you did, what you expected, what happened;
- the **MIDI diagnostic** file for anything about the keyboard: *Keyboard > MIDI diagnostic...*, reproduce the
  problem, then *Save...*.

## Translate / Traduire

See [docs/TRANSLATING.md](docs/TRANSLATING.md). No programming needed.

## Code

- C++20 and Qt 6, CMake. Build with `./build_linux.sh` (or the macOS / Windows script): it runs every test.
- Code and comments in English; every text shown to the user goes through `tr("...")` (see docs/TRANSLATING.md),
  and `python3 tools/i18n/ts_tool.py update` adds it to the translation files.
- The layer that talks to the keyboard (`src/device/`) is tested without a device (`tests/test_device_core.cpp`):
  add a test for every port name, message or rule you add.
- One topic per pull request, with what it changes for the user.

By contributing, you agree that your contribution is published under the GNU GPL version 3 or later.
