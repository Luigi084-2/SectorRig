# The SFZ instrument catalogue

`data/sfz-catalog.json` lists the free SFZ instruments Ritournelle offers to download. It is made here, by hand
for the choices and by script for what can be measured, and checked before it is written.

## Files

- `source.json`: the choices. Which repositories, which of their programs (.sfz files), the name and family of
  each, the author, the licence as read in the repository's LICENSE, the credit for CC-BY. Also what was left out
  and why (`excluded`).
- `gmref.cpp`: the level of the General MIDI sound standing for each family, at the notes sfzcheck found.
- `sfzcheck.cpp`: loads each .sfz as Ritournelle plays it (Synth: FluidSynth and sfizz, off line), counts its
  regions, finds a note that sounds and measures its level against the General MIDI piano (same note, velocity
  100). One line per file in `check.tsv`.
- `make_catalog.py`: writes `data/sfz-catalog.json` from both, adding for each instrument the commit it is pinned
  to, its download (GitHub's zip of that commit), its installed size, its number of files and a hash of its
  content. It refuses an instrument whose licence does not allow sharing and commercial use (never "NC"), whose
  program is missing or failed its check, or whose sound files git changes when checking them out.

## The content hash

SHA-256 of the sorted lines `path NUL sha256-of-the-file LF` over every file of the commit (`.git` aside).
Ritournelle computes the same after unpacking: a zip GitHub rebuilds with other bytes still matches, a changed
or missing file never does. GitHub's zip is made by `git archive`, which applies the repository's
`.gitattributes`: a `* text eol=crlf` rule damages WAV samples there (karoryfer.black-and-green-guitars), hence
the check of the sound files against what the repository stores.

## Making it again

```sh
# 1. Clones, one per repository, named "<owner>.<repo>"
mkdir clones && cd clones
for r in $(python3 -c "import json;print(' '.join(i['repo'] for i in json.load(open('../source.json'))['instruments']))"); do
  git clone --depth 1 "https://github.com/$r" "${r/\//.}"
done
cd ..
# 2. The check (sfzcheck is built with Ritournelle's audio core: see the comment at its top), on every .sfz
find clones -mindepth 2 -maxdepth 3 -iname '*.sfz' | sort | while IFS= read -r f; do
  ./sfzcheck GeneralUser-GS.sf2 "$f" 2>err.txt | tr -d '\n'; printf '\t%s\n' "$(grep -ciE 'could not resolve|not found|Removing the region|cannot open|error' err.txt)"
done > check.tsv
# 3. The level of the General MIDI sound of each family, at the notes found (gmref: built like sfzcheck)
python3 make_catalog.py --pairs clones check.tsv | ./gmref GeneralUser-GS.sf2 > gmref.tsv
# 4. The catalogue
python3 make_catalog.py clones check.tsv
```

Last made: 2026-12-14 (gains added; same instruments and hashes as 2026-12-09), 52 instruments, 86 programs (38 under 50 MiB: 354 MiB; 14 larger: 5.7 GiB, VSCO 2 CE alone 3 GiB).

## Levels

`level_db`: how loud each program sounds against the General MIDI piano, at the note sfzcheck found, velocity 100,
measured on the loudest 50 ms (so a plucked or struck sound and a held one compare by how loud they are heard, not
by how long they last). `gain_db`: what brings it to the level of the General MIDI sound standing for its family
(gmref.cpp: Vibraphone for chromatic percussion, Violin for strings, the standard kit for drum kits...) at the
same note, kept between -12 and +18 dB, in half dB. Ritournelle applies it (Sound::gainDb, per instrument, in
sfizz's output); the SFZ instruments window shows it and lets the person change it.
