#!/usr/bin/env python3
"""Rend une SectorRig.app autonome et cohérente après macdeployqt (Qt de vcpkg en bibliothèques .dylib).

Usage : fix_bundle.py <SectorRig.app> <dossier lib vcpkg> [<autre dossier lib> ...]

Pourquoi : vcpkg fournit Qt en .dylib (libQt6Core.6.dylib -> libQt6Core.6.12.0.dylib) et non en frameworks ;
macdeployqt copie alors les bibliothèques sous un nom et laisse les plugins (Cocoa, styles, images) pointer vers
un autre (@rpath/libQt6Core.6.dylib) : l'application ne démarrerait pas.

Ce que fait le script, jusqu'à ce que plus rien ne change :
  1. chaque bibliothèque est présente UNE seule fois dans Contents/Frameworks (identifiée par son nom sans numéro
     de version : libQt6Core.6.dylib, libQt6Core.6.12.0.dylib -> « libQt6Core ») ; une bibliothèque manquante est
     copiée depuis le dossier vcpkg (fichier réel, pas le lien) ;
  2. toute référence non système de tout binaire de l'application (exécutable, bibliothèques, plugins) devient
     « @rpath/<fichier présent dans Frameworks> » ; l'identifiant de chaque bibliothèque aussi ;
  3. chemins de recherche : exécutable -> @executable_path/../Frameworks, plugins -> @loader_path/../../Frameworks,
     bibliothèques -> @loader_path ; les chemins absolus (dossier de compilation, vcpkg) sont retirés.
Puis il vérifie que chaque référence se résout dans l'application (code 1 sinon, avec la liste).
La signature est à refaire ensuite (codesign), les binaires ayant été modifiés.

Outils : otool et install_name_tool de Xcode (variables OTOOL / INSTALL_NAME_TOOL pour en utiliser d'autres,
par exemple ceux de LLVM pour les essais sous Linux).
"""
import os
import re
import shutil
import subprocess
import sys

OTOOL = os.environ.get("OTOOL", "otool")
INT = os.environ.get("INSTALL_NAME_TOOL", "install_name_tool")
MAGICS = {b"\xcf\xfa\xed\xfe", b"\xfe\xed\xfa\xcf", b"\xca\xfe\xba\xbe", b"\xbe\xba\xfe\xca"}
SYSTEM = ("/System/", "/usr/lib/")


def run(args):
    r = subprocess.run(args, capture_output=True, text=True)
    if r.returncode != 0:
        raise RuntimeError(f"{' '.join(args)} : {r.stderr.strip()}")
    return r.stdout


def is_macho(path):
    if os.path.islink(path) or not os.path.isfile(path):
        return False
    with open(path, "rb") as f:
        return f.read(4) in MAGICS


def machos(app):
    out = []
    for d, _, names in os.walk(app):
        for n in names:
            p = os.path.join(d, n)
            if is_macho(p):
                out.append(p)
    return sorted(out)


def key(name):
    """Nom d'une bibliothèque sans numéro de version : libQt6Core.6.12.0.dylib -> libQt6Core."""
    base = name[:-6] if name.endswith(".dylib") else name
    m = re.search(r"\.\d", base)
    return base[: m.start()] if m else base


def own_id(path):
    lines = run([OTOOL, "-D", path]).splitlines()
    return lines[1].strip() if len(lines) > 1 else None


def deps(path):
    """Dépendances (sans l'identifiant de la bibliothèque elle-même)."""
    me = own_id(path)
    out, seen_me = [], False
    for line in run([OTOOL, "-L", path]).splitlines()[1:]:
        line = line.strip()
        if not line or line.endswith(":"):
            continue
        d = line.split(" (")[0].strip()
        if d == me and not seen_me:
            seen_me = True
            continue
        if d not in out:
            out.append(d)
    return out


def rpaths(path):
    out, want = [], False
    for line in run([OTOOL, "-l", path]).splitlines():
        s = line.strip()
        if s.startswith("cmd "):
            want = s == "cmd LC_RPATH"
        elif want and s.startswith("path "):
            out.append(s[5:].split(" (offset")[0].strip())
            want = False
    return out


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        return 2
    app = os.path.abspath(sys.argv[1])
    libdirs = [os.path.abspath(d) for d in sys.argv[2:]]
    fw = os.path.join(app, "Contents", "Frameworks")
    plugins = os.path.join(app, "Contents", "PlugIns")
    exe_dir = os.path.join(app, "Contents", "MacOS")
    os.makedirs(fw, exist_ok=True)

    # 1. Index des bibliothèques déjà dans Frameworks (fichiers réels ; un seul par nom sans version).
    index = {}
    for n in sorted(os.listdir(fw)):
        p = os.path.join(fw, n)
        if n.endswith(".dylib") and is_macho(p):
            k = key(n)
            if k in index:
                print(f"[ERREUR] deux copies de {k} dans Frameworks : {index[k]} et {n}")
                return 1
            index[k] = n
    # Les liens (libQt6Core.6.dylib -> libQt6Core.6.12.0.dylib) sont remplacés par des références directes.
    for n in os.listdir(fw):
        p = os.path.join(fw, n)
        if os.path.islink(p) and n.endswith(".dylib"):
            os.unlink(p)

    def find_in_libdirs(name):
        for d in libdirs:
            p = os.path.join(d, name)
            if os.path.exists(p):
                return os.path.realpath(p)
        # même bibliothèque sous un autre numéro de version
        k = key(name)
        for d in libdirs:
            for n in sorted(os.listdir(d)):
                p = os.path.join(d, n)
                if n.endswith(".dylib") and key(n) == k and os.path.exists(p):
                    return os.path.realpath(p)
        return None

    missing = []
    changed = True
    passes = 0
    while changed and passes < 20:
        changed = False
        passes += 1
        missing = []
        for f in machos(app):
            for d in deps(f):
                if d.startswith(SYSTEM) or ".framework/" in d:
                    continue
                name = os.path.basename(d)
                k = key(name)
                if k not in index:
                    src = find_in_libdirs(name)
                    if not src:
                        missing.append((f, d))
                        continue
                    tname = os.path.basename(src)
                    dst = os.path.join(fw, tname)
                    shutil.copy2(src, dst)
                    os.chmod(dst, 0o755)
                    index[k] = tname
                    changed = True
                    print(f"[INFO] ajoutée : {tname} (pour {os.path.relpath(f, app)})")
                new = "@rpath/" + index[k]
                if d != new:
                    run([INT, "-change", d, new, f])

    # 2. Identifiants des bibliothèques de Frameworks.
    for n in index.values():
        p = os.path.join(fw, n)
        if own_id(p) != "@rpath/" + n:
            run([INT, "-id", "@rpath/" + n, p])

    # 3. Chemins de recherche.
    for f in machos(app):
        if f.startswith(exe_dir + os.sep):
            want = "@executable_path/../Frameworks"
        elif f.startswith(plugins + os.sep):
            depth = os.path.relpath(os.path.dirname(f), os.path.join(app, "Contents")).count(os.sep) + 1
            want = "@loader_path/" + "../" * depth + "Frameworks"
        else:
            want = "@loader_path"
        for r in rpaths(f):
            if r.startswith("/"):   # dossier de compilation, vcpkg : n'existe pas chez l'utilisateur
                run([INT, "-delete_rpath", r, f])
        if want not in rpaths(f):
            run([INT, "-add_rpath", want, f])

    # 4. Vérification : chaque référence non système se résout dans l'application.
    bad = list(missing)
    for f in machos(app):
        for d in deps(f):
            if d.startswith(SYSTEM):
                continue
            if d.startswith("@rpath/"):
                if not os.path.exists(os.path.join(fw, d[len("@rpath/"):])):
                    bad.append((f, d))
            elif d.startswith("@executable_path/"):
                if not os.path.exists(os.path.normpath(os.path.join(exe_dir, d[len("@executable_path/"):]))):
                    bad.append((f, d))
            elif d.startswith("@loader_path/"):
                if not os.path.exists(os.path.normpath(os.path.join(os.path.dirname(f), d[len("@loader_path/"):]))):
                    bad.append((f, d))
            else:
                bad.append((f, d))
    print(f"[INFO] {len(index)} bibliothèques dans Frameworks, {len(machos(app))} binaires, {passes} passe(s).")
    if bad:
        print("[ERREUR] références non résolues :")
        for f, d in sorted(set(bad)):
            print(f"    {os.path.relpath(f, app)} -> {d}")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
