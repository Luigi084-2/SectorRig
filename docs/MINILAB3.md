# The MiniLab 3 seen from the computer / Le MiniLab 3 vu de l'ordinateur

What SectorRig relies on, where it comes from, and what is still to be checked on a real keyboard.
Arturia publishes no documentation of these messages: everything here was measured by the community.

## Ports

The MiniLab 3 has four USB MIDI ports: **MIDI** (keys, controls, display and lights), **DIN THRU**,
**MCU/HUI** and **ALV**. SectorRig only uses **MIDI**, in and out. Each system names them its own way;
`src/device/MidiPorts.cpp` reads every spelling known (tested in `tests/test_device_core.cpp`):

| System | Main port as RtMidi names it |
|---|---|
| Linux (ALSA) | `Minilab3:Minilab3 MIDI 24:0`, or `Minilab3:Minilab3 MIDI 1 24:0` without jack names |
| macOS (CoreMIDI) | `Minilab3 MIDI` or `Minilab3 Minilab3 MIDI` |
| Windows (WinMM) | `Minilab3` (the others: `MIDIIN2 (Minilab3)`...) |

## Modes

The keyboard has three programs: Arturia, **DAW** and User, cycled with **Shift + Pad 3**. The computer cannot
switch them. SectorRig drives the DAW program and recognises the controls of the Arturia program to tell the
user to switch (labsupport `cs_other_mode`).

## Messages (DAW program), from labsupport

- Pads 1-8 (bank A) and 9-16 (bank B): notes 36-51 on channel 10.
- Knobs: CC 86-87, 89-90, 110-111, 116-117 (absolute); faders: CC 14-15, 30-31; main encoder: CC 28 (relative),
  its click CC 118; Shift: CC 27; Shift + Pads 4-8 (loop, stop, play, record, tap): CC 105-109.
- System exclusive messages to the keyboard, header `F0 00 20 6B 7F 42`:
  take / give back the display `02 02 40 6A 21` / `... 20`; two lines of text `04 02 60 01 <text> 00 02 <text> 00`;
  value bar `04 02 60 1F <03 knob | 04 fader> 01 <value> 00 00 ...`; pad light `02 02 16 <LED> <r> <g> <b>`
  (pads 1-8: LEDs 34-3B, 9-16: 44-4B; values 0-127).
- The display shows 7-bit ASCII only, about 30 characters a line. A value bar is drawn only right after a control
  moved. The firmware may redraw its own screen: SectorRig writes its text again after a pause.

## Measured on a MiniLab 3, firmware 1.1.1.78 (December 2026, SectorRig's MIDI diagnostic)

- **Identity**: the four version bytes come least significant first (`4E 01 01 01` = 1.1.1.78), like the family
  and model numbers.
- **Keys**: channel 1. **Pitch strip**: full pitch-bend range. **Modulation strip**: CC 1, 0 to 124.
  **Sustain pedal**: CC 64.
- **Pads**: notes 36-43 (bank A) and 44-51 (bank B) on channel 10, then polyphonic pressure (`A9 <note> <value>`,
  0-127) about every 7.5 ms while the pad is held.
- **Knobs** (absolute): CC 86, 87, 89, 90, 110, 111, 116, 117. **Faders**: CC 14, 15, 30, 31.
- **Main encoder**: CC 28, relative around 64 (65/66 one way, 61/62 the other), 2 to 3 messages per detent; its
  click CC 118.
- **Shift**: CC 27 in the DAW program, **CC 9 in the User program**. Shift + Pads 4-8: CC 105-109 (Loop, Stop,
  Play, Rec, Tap); SectorRig uses them for its loop (Pad 4 undo, 5 stop, 6 play / stop, 7 record, 8 tap tempo).
  In SectorRig, the pads of bank B (notes 44-51) are the layers of the loop, lit with the pad-colour SysEx.
- **Arpeggiator** (Shift + Pad 1, four dots on the display when on): the keyboard sends the notes it plays, so a
  held note repeats and a chord comes note by note. Nothing tells the computer it is on.
- **State messages the keyboard sends by itself** (`src/device/DeviceState.cpp`):
  `F0 00 20 6B 7F 42 02 00 40 63 <bank> F7` when the pad bank changes (00 = A, 01 = B), and
  `F0 00 20 6B 7F 42 02 00 40 62 <program> F7` when the program changes (02 = DAW, 01 = User; 00 presumably
  Arturia, not seen yet). SectorRig uses them to show the bank and to ask for the DAW program.
- **Hold and Oct** send nothing: the keyboard transposes and holds by itself. The arpeggiator sends the notes it
  plays.

## Sources

- [labsupport](https://github.com/probonopd/labsupport) (BSD-2-Clause), `src/cs_minilab3.c`: measured on a device.
- [sysex-controls](https://github.com/soyersoyer/sysex-controls) (GPL-3.0): Linux editor of the keyboard's
  settings (User programs), the reference for a future settings page.
- [arturia-minilab-cli](https://github.com/ELI7VH/arturia-minilab-cli) (GPL-3.0): preset read/write protocol.
- Community notes: Janiczek's gist (pad colours, from Arturia's Bitwig extension), MiniDexed (display).

## To check on a real keyboard (MIDI diagnostic window)

- [x] The order of the four firmware version bytes in the identity reply (least significant first).
- [x] Touch strips: pitch bend and CC 1 (modulation) in the DAW program.
- [x] Pad pressure (aftertouch): polyphonic pressure on channel 10.
- [ ] Program byte of the Arturia program in the `40 62` message (00 presumed).
- [ ] Ports under Windows 11 with the new Windows MIDI Services.
- [ ] The display after a program change and after the keyboard goes to sleep.
- [ ] Propose these measurements to labsupport (CC 9 of the User program, state messages).
