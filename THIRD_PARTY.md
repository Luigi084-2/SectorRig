# Third-party software / Logiciels tiers

SectorRig is free software under the GNU General Public License, version 3 or later (see `LICENSE`).
It is a fork of [Ritournelle](https://github.com/Luigi084/Ritournelle) 1.0 by Luigi LAPLACE and contributors
(GPL-3.0-or-later, commit `7a3fcfa`, 2026-12-14), modified since 2026-12-22: see `CHANGELOG.md`.
It uses the following software, each under its own licence.

| Software | Version | Licence | Where | Use |
|---|---|---|---|---|
| [Qt](https://www.qt.io) | 6 (system packages on Linux, vcpkg on Windows and macOS) | LGPL-3.0 | linked dynamically | user interface, network (updates) |
| [labsupport](https://github.com/probonopd/labsupport) by Simon Peter | commit `5415573` (2026-12-01) | BSD-2-Clause | `third_party/labsupport/` (KeyLab mk3 pad lights fixed; MiniLab 37, button lamps and labels of the buttons under the display added, see its UPSTREAM.txt) | MiniLab 3 and KeyLab protocols: ports, controls, display, lights |
| [RtMidi](https://github.com/thestk/rtmidi) by Gary P. Scavone | 6.0.0 | MIT-like (see `third_party/rtmidi/LICENSE`) | `third_party/rtmidi/` (unchanged) | MIDI ports (ALSA, CoreMIDI, Windows MM) |
| [sfizz](https://github.com/sfztools/sfizz) by the sfizz contributors | 1.2.3 (with its submodules: Abseil, SIMDe, ghc filesystem, dr_libs, stb_vorbis, libaiff, WavPack, pugixml, KISS FFT, hiir, cephes, cpuid, Surge tunings…) | BSD-2-Clause; its parts Apache-2.0, MIT, BSD, zlib, Boost-1.0, WTFPL, public domain (list in `third_party/sfizz/UPSTREAM-RITOURNELLE.txt`) | `third_party/sfizz/` (trimmed of its tests and tools; three small fixes, see its UPSTREAM-RITOURNELLE.txt) | SFZ player for sample libraries (SfzSynth); no SFZ instrument offered in the application yet |
| [miniaudio](https://github.com/mackron/miniaudio) by David Reid | 0.11.26 | public domain or MIT-0 (see `third_party/miniaudio/LICENSE`) | `third_party/miniaudio/` (unchanged) | sound output (WASAPI, DirectSound, Core Audio, PulseAudio, ALSA) |
| [ASIO SDK](https://github.com/audiosdk/asio) by Steinberg Media Technologies GmbH | 2.3.4 (commit `496a076`) | GPL-3.0 (one of its two licences, the one used here) | `third_party/asio/` (three headers, unchanged) | ASIO drivers on Windows. ASIO is a trademark and software of Steinberg Media Technologies GmbH |
| [FluidSynth](https://www.fluidsynth.org) | 2.6.3 (vcpkg, Windows and macOS); the distribution's on Linux | LGPL-2.1-or-later | linked dynamically | synthesizer (SoundFont 2 banks) |
| [libsndfile](https://github.com/libsndfile/libsndfile) | 1.2.2 (vcpkg, Windows and macOS, with its codecs below); the distribution's on Linux | LGPL-2.1-or-later | linked dynamically | writing recordings (FLAC, Ogg Opus, MP3) |
| [libFLAC / libogg](https://xiph.org) | vcpkg (Windows and macOS) | BSD-3-Clause | linked dynamically (through libsndfile) | FLAC files, Ogg container |
| [Opus](https://opus-codec.org) and [libvorbis](https://xiph.org/vorbis/) | vcpkg (Windows and macOS) | BSD-3-Clause | linked dynamically (through libsndfile) | Ogg Opus files |
| [LAME](https://lame.sourceforge.io) | vcpkg (Windows and macOS) | LGPL-2.0-or-later | linked dynamically (through libsndfile) | MP3 files |
| [mpg123](https://www.mpg123.de) | vcpkg (Windows and macOS) | LGPL-2.1 | linked dynamically (through libsndfile) | MP3 reading (part of libsndfile's MP3 support) |
| [NeuralAmpModelerCore](https://github.com/sdatkinson/NeuralAmpModelerCore) by Steven Atkinson, with [nlohmann/json](https://github.com/nlohmann/json) | commit `98e6836` | MIT, MIT | `third_party/nam/` (unchanged) | amplifier captures (.nam) and impulse responses in the rig |
| [Eigen](https://eigen.tuxfamily.org) | 3.4.0 (headers) | MPL-2.0 (some files BSD; `third_party/eigen/COPYRIGHT`) | `third_party/eigen/` (unchanged) | matrix computation of NeuralAmpModelerCore |
| [zlib](https://zlib.net) | vcpkg (Windows and macOS); the distribution's on Linux | Zlib | linked dynamically | reading compressed MusicXML (.mxl) |
| [Mutopia Project](https://www.mutopiaproject.org) pieces | received on request (Scores > Free libraries), not shipped | public domain or Creative Commons (as each piece says; shown with it) | downloaded into the user's folder with their source and licence | free library of pieces |
| Pieces in `src/resources/scores` | works in the public domain (Beethoven, Bach, Pachelbel, Gruber, Pierpont, traditional songs) | arrangements: GPL-3.0-or-later | compiled into SectorRig | the Scores tab |
| Ritournelle 80s | made for [Ritournelle](https://github.com/Luigi084/Ritournelle) | GPL-3.0-or-later (Ritournelle's own work) | computed at build time by `tools/synthbank/make_80s_bank.cpp`, shipped in `sounds/` | 20 synthesizer sounds of the 1980s: analog waves and FM synthesized from nothing, no recording of anyone's instrument |
| [GeneralUser GS](https://github.com/mrbumpy409/GeneralUser-GS) by S. Christian Collins | 2.0.3 (commit `684543d`) | GeneralUser GS licence v2.0 (free use, including in software; see `third_party/generaluser-gs/LICENSE.txt`) | downloaded at build time, shipped in `sounds/` with its licence | the sounds: 274 instruments, 13 drum kits |

Tools used to build the packages (not shipped): [linuxdeploy](https://github.com/linuxdeploy/linuxdeploy) and its Qt
plugin (MIT), [Inno Setup](https://jrsoftware.org/isinfo.php) (Inno Setup licence), [vcpkg](https://github.com/microsoft/vcpkg) (MIT).

The protocol knowledge of the MiniLab 3 also comes from the work, published under free licences, of
[soyersoyer/sysex-controls](https://github.com/soyersoyer/sysex-controls) (GPL-3.0) and the community notes listed in
`docs/MINILAB3.md`.

MiniLab and Arturia are trademarks of Arturia. SectorRig is an independent project, not affiliated with
nor endorsed by Arturia.
