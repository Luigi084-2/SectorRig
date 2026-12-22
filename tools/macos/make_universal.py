#!/usr/bin/env python3
"""Fusionne deux SectorRig.app (arm64 et x86_64) en une application universelle.

Usage : make_universal.py <arm64/SectorRig.app> <x86_64/SectorRig.app> <sortie/SectorRig.app>

Chaque fichier Mach-O (exécutable, bibliothèque, plugin) présent dans les deux applications est assemblé
avec « lipo -create » ; les autres fichiers (ressources, Info.plist…) sont repris de la version arm64.
Les liens symboliques (structure des frameworks Qt) sont recréés tels quels.

Sûreté : un fichier Mach-O présent dans une seule des deux applications, ou déjà multi-architecture, arrête
la fusion (code 1) : on ne livre jamais une application qui ne démarrerait que sur un type de Mac.
"""
import os
import shutil
import subprocess
import sys

LIPO = os.environ.get("LIPO", "lipo")   # autre outil possible pour les essais (llvm-lipo)
THIN = {b"\xcf\xfa\xed\xfe", b"\xfe\xed\xfa\xcf", b"\xce\xfa\xed\xfe", b"\xfe\xed\xfa\xce"}   # Mach-O 64 / 32 bits
FAT = {b"\xca\xfe\xba\xbe", b"\xbe\xba\xfe\xca", b"\xca\xfe\xba\xbf"}


def kind(path):
    """'thin', 'fat' ou None (pas un Mach-O)."""
    try:
        with open(path, "rb") as f:
            magic = f.read(4)
    except OSError:
        return None
    if magic in THIN:
        return "thin"
    if magic in FAT:
        return "fat"
    return None


def walk(root):
    """Chemins relatifs : (dossiers, fichiers ordinaires, liens symboliques)."""
    dirs, files, links = [], [], []
    for d, subdirs, names in os.walk(root, followlinks=False):
        rel = os.path.relpath(d, root)
        for s in list(subdirs):
            p = os.path.join(d, s)
            r = os.path.normpath(os.path.join(rel, s))
            if os.path.islink(p):
                links.append(r)
                subdirs.remove(s)   # ne pas descendre dans un lien
            else:
                dirs.append(r)
        for n in names:
            p = os.path.join(d, n)
            r = os.path.normpath(os.path.join(rel, n))
            (links if os.path.islink(p) else files).append(r)
    return dirs, files, links


def main():
    if len(sys.argv) != 4:
        print(__doc__)
        return 2
    arm, x86, out = (os.path.abspath(a) for a in sys.argv[1:])
    for a in (arm, x86):
        if not os.path.isdir(a):
            print(f"[ERREUR] application introuvable : {a}")
            return 1
    if os.path.exists(out):
        shutil.rmtree(out)

    adirs, afiles, alinks = walk(arm)
    xdirs, xfiles, xlinks = walk(x86)
    xfiles_set, xlinks_set = set(xfiles), set(xlinks)
    problems, merged, copied = [], 0, 0

    os.makedirs(out)
    for d in sorted(set(adirs) | set(xdirs)):
        os.makedirs(os.path.join(out, d), exist_ok=True)

    for r in sorted(afiles):
        a, x, o = os.path.join(arm, r), os.path.join(x86, r), os.path.join(out, r)
        k = kind(a)
        if k is None:
            shutil.copy2(a, o)
            copied += 1
            continue
        if k == "fat":
            problems.append(f"déjà multi-architecture (inattendu) : {r}")
            continue
        if r not in xfiles_set or kind(x) != "thin":
            problems.append(f"Mach-O absent de la version x86_64 : {r}")
            continue
        res = subprocess.run([LIPO, "-create", a, x, "-output", o], capture_output=True, text=True)
        if res.returncode != 0:
            problems.append(f"lipo a échoué pour {r} : {res.stderr.strip()}")
            continue
        shutil.copymode(a, o)
        merged += 1

    for r in sorted(set(xfiles) - set(afiles)):
        x, o = os.path.join(x86, r), os.path.join(out, r)
        if kind(x) is not None:
            problems.append(f"Mach-O absent de la version arm64 : {r}")
        else:
            shutil.copy2(x, o)
            copied += 1

    for r in sorted(set(alinks) | xlinks_set):
        src = os.path.join(arm, r) if r in alinks else os.path.join(x86, r)
        target = os.readlink(src)
        if r in alinks and r in xlinks_set and os.readlink(os.path.join(x86, r)) != target:
            problems.append(f"lien symbolique différent selon l'architecture : {r}")
        o = os.path.join(out, r)
        os.makedirs(os.path.dirname(o), exist_ok=True)
        os.symlink(target, o)

    print(f"[INFO] {merged} fichiers Mach-O fusionnés (arm64 + x86_64), {copied} autres fichiers copiés.")
    if problems:
        print("[ERREUR] fusion impossible :")
        for p in problems:
            print("   ", p)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
