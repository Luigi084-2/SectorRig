#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Writes data/sfz-catalog.json, the catalogue of free SFZ instruments Ritournelle offers to download.

From tools/sfz-catalog/source.json (the choices, written by hand) and clones of the instruments' repositories
(git clone --depth 1, made by the person running this, see README.md), it adds what can be measured:

- the commit each instrument is pinned to, and its download (GitHub's zip of that commit: never changes);
- the installed size, the number of files, and a hash of the content (SHA-256 of the sorted lines
  "path NUL sha256-of-the-file LF", .git left out): Ritournelle checks it after unpacking, so a zip GitHub would
  rebuild with other bytes still matches, and a changed file never does;
- for each program, its level against the General MIDI piano (tools/sfz-catalog/check.tsv, written by the
  sfzcheck program: Synth off line, the same note at velocity 100), in dB, and the gain that brings it to the
  level of the General MIDI sounds of its family (gmref.tsv beside check.tsv, written by the gmref program:
  the General MIDI sound standing for the family, against the piano, at the same note). Ritournelle applies the
  gain; the person can change it.

It refuses an instrument whose licence is not one that allows sharing and commercial use, whose program file is
missing, whose check did not load, did not sound or lacked samples, or whose sound files git changes when it
checks them out (a .gitattributes "text" rule on binary files: GitHub's zip is made the same way, so the samples
would reach users damaged).

Usage: make_catalog.py CLONES_DIR CHECK_TSV [OUTPUT]
       make_catalog.py --pairs CLONES_DIR CHECK_TSV   (the "family note" lines gmref reads)
  CLONES_DIR holds one clone per repository, named "<owner>.<repo>" (freepats.ocarina1, sfzinstruments.SplendidGrandPiano).
"""
import datetime
import hashlib
import json
import os
import subprocess
import sys

LICENCES = {
    "CC0-1.0": "https://creativecommons.org/publicdomain/zero/1.0/",
    "Public domain": "",
    "CC-BY-3.0": "https://creativecommons.org/licenses/by/3.0/",
    "CC-BY-4.0": "https://creativecommons.org/licenses/by/4.0/",
    "GPL-2.0": "https://www.gnu.org/licenses/old-licenses/gpl-2.0.html",
    "GPL-3.0": "https://www.gnu.org/licenses/gpl-3.0.html",
}
NEEDS_CREDIT = {"CC-BY-3.0", "CC-BY-4.0"}
LIGHT = 50 * 1024 * 1024  # under this installed size: the light selection


def content(folder):
    files = []
    for root, dirs, names in os.walk(folder):
        dirs[:] = [d for d in dirs if d != ".git"]
        for n in names:
            p = os.path.join(root, n)
            rel = os.path.relpath(p, folder).replace(os.sep, "/")
            with open(p, "rb") as f:
                files.append((rel, os.path.getsize(p), hashlib.sha256(f.read()).hexdigest()))
    files.sort()
    digest = hashlib.sha256("".join(f"{r}\0{h}\n" for r, _, h in files).encode()).hexdigest()
    return sum(s for _, s, _ in files), len(files), digest


def damaged_by_checkout(folder):
    """Sound files whose checked-out bytes (as in GitHub's zip) differ from what the repository stores."""
    listed = subprocess.check_output(["git", "-C", folder, "ls-files", "-s"], text=True).splitlines()
    audio = [(l.split()[1], l.split("\t", 1)[1]) for l in listed
             if l.lower().endswith((".wav", ".flac", ".ogg", ".aif", ".aiff"))]
    if not audio:
        return 0
    hashes = subprocess.run(["git", "-C", folder, "hash-object", "--no-filters", "--stdin-paths"],
                            input="\n".join(p for _, p in audio), capture_output=True, text=True, check=True).stdout.split()
    return sum(1 for (blob, _), h in zip(audio, hashes) if blob != h)


def ref_note(program, note):
    """The General MIDI note the reference is measured at: for a kit with a drum_map, the General MIDI note that
    plays the key sfzcheck found (the kick of a kit laid out from key 48 is compared with the kick of the
    standard kit, not with its tom 48)."""
    if "ref_note" in program:   # chosen by hand: the key sfzcheck found has no General MIDI note of its own
        return program["ref_note"]
    for gm, key in sorted((int(k), v) for k, v in program.get("drum_map", {}).items()):
        if key == note:
            return gm
    return note


GAIN_MIN, GAIN_MAX = -12.0, 18.0   # dB: beyond, a level measured on one note is not trusted further


def read_checks(check_tsv):
    checks = {}
    for line in open(check_tsv, encoding="utf-8"):
        f = line.rstrip("\n").split("\t")
        if len(f) >= 9:
            checks[os.path.normpath(f[0])] = {"ok": f[1] == "1", "note": int(f[4]), "db": float(f[7]), "missing": int(f[8])}
    return checks


def pairs(clones, check_tsv):
    here = os.path.dirname(os.path.abspath(__file__))
    source = json.load(open(os.path.join(here, "source.json"), encoding="utf-8"))
    checks, seen = read_checks(check_tsv), set()
    for ins in source["instruments"]:
        owner, repo = ins["repo"].split("/")
        for p in ins["programs"]:
            c = checks.get(os.path.normpath(os.path.join(clones, f"{owner}.{repo}", p["file"])))
            if c and c["note"] >= 0:
                pair = (p["family"], ref_note(p, c["note"]))
                if pair not in seen:
                    seen.add(pair)
                    print(*pair)


def main():
    if len(sys.argv) == 4 and sys.argv[1] == "--pairs":
        pairs(sys.argv[2], sys.argv[3])
        return
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    clones, check_tsv = sys.argv[1], sys.argv[2]
    gmref_tsv = os.path.join(os.path.dirname(os.path.abspath(check_tsv)), "gmref.tsv")
    refs = {}
    for line in open(gmref_tsv, encoding="utf-8"):
        f = line.split()
        if len(f) == 3:
            refs[(int(f[0]), int(f[1]))] = float(f[2])
    here = os.path.dirname(os.path.abspath(__file__))
    out_path = sys.argv[3] if len(sys.argv) > 3 else os.path.join(here, "..", "..", "data", "sfz-catalog.json")
    source = json.load(open(os.path.join(here, "source.json"), encoding="utf-8"))
    checks = read_checks(check_tsv)
    errors, instruments = [], []
    for ins in source["instruments"]:
        owner, repo = ins["repo"].split("/")
        folder = os.path.join(clones, f"{owner}.{repo}")
        lic = ins["license"]
        if lic not in LICENCES:
            errors.append(f"{ins['id']}: licence {lic} not allowed")
            continue
        if lic in NEEDS_CREDIT and not ins.get("attribution"):
            errors.append(f"{ins['id']}: {lic} needs an attribution")
        if not os.path.isdir(folder):
            errors.append(f"{ins['id']}: no clone in {folder}")
            continue
        commit = subprocess.check_output(["git", "-C", folder, "rev-parse", "HEAD"], text=True).strip()
        damaged = damaged_by_checkout(folder)
        if damaged:
            errors.append(f"{ins['id']}: {damaged} sound files changed by git's checkout (see its .gitattributes)")
            continue
        size, count, digest = content(folder)
        programs = []
        for p in ins["programs"]:
            path = os.path.normpath(os.path.join(folder, p["file"]))
            c = checks.get(path)
            if not os.path.isfile(path):
                errors.append(f"{ins['id']}: no file {p['file']}")
            elif c is None:
                errors.append(f"{ins['id']}: {p['file']} not checked")
            elif not c["ok"] or c["note"] < 0 or c["missing"]:
                errors.append(f"{ins['id']}: {p['file']} failed its check")
            elif (p["family"], ref_note(p, c["note"])) not in refs:
                errors.append(f"{ins['id']}: {p['file']}: no reference level in {gmref_tsv} (run gmref)")
            else:
                gain = refs[(p["family"], ref_note(p, c["note"]))] - c["db"]
                gain = round(min(GAIN_MAX, max(GAIN_MIN, gain)) * 2) / 2   # half dB steps
                entry_p = {"file": p["file"], "name": p["name"], "family": p["family"], "level_db": c["db"],
                           "gain_db": gain}
                if p.get("drum_map"):
                    entry_p["drum_map"] = {k: v for k, v in sorted(p["drum_map"].items(), key=lambda kv: int(kv[0]))}
                programs.append(entry_p)
        entry = {
            "id": ins["id"], "name": ins["name"], "author": ins["author"],
            "license": lic, "license_url": LICENCES[lic], "homepage": ins["homepage"],
            "download": {"url": f"https://codeload.github.com/{owner}/{repo}/zip/{commit}", "root": f"{repo}-{commit}"},
            "commit": commit, "installed_bytes": size, "files": count, "content_sha256": digest,
            "selection": "light" if size < LIGHT else "large",
            "programs": programs,
        }
        if ins.get("attribution"):
            entry["attribution"] = ins["attribution"]
        instruments.append(entry)
    if errors:
        sys.exit("Not written:\n  " + "\n  ".join(errors))
    catalogue = {
        "format": 1,
        "generated": datetime.date.today().isoformat(),
        "about": "Free SFZ instruments Ritournelle offers to download (tools/sfz-catalog). Each one pinned to a commit "
                 "and checked by its content hash after unpacking.",
        "instruments": instruments,
    }
    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    with open(out_path, "w", encoding="utf-8") as f:
        json.dump(catalogue, f, ensure_ascii=False, indent=1)
        f.write("\n")
    light = [i for i in instruments if i["selection"] == "light"]
    print(f"{len(instruments)} instruments ({len(light)} light, {sum(i['installed_bytes'] for i in light) / 1048576:.0f} MiB; "
          f"{len(instruments) - len(light)} large, {sum(i['installed_bytes'] for i in instruments if i['selection'] == 'large') / 1048576:.0f} MiB), "
          f"{sum(len(i['programs']) for i in instruments)} programs -> {out_path}")


if __name__ == "__main__":
    main()
