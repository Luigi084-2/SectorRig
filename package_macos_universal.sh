#!/usr/bin/env bash
# Assemble l'application universelle (Apple Silicon + Intel) et l'image disque à distribuer.
# Entrée : dist/SectorRig-arm64.app.tar.gz et dist/SectorRig-x86_64.app.tar.gz (package_macos.sh sur chaque type de Mac).
# 1. fusionne les deux applications (tools/macos/make_universal.py, lipo) ;
# 2. vérifie que chaque binaire contient bien arm64 ET x86_64 ;
# 3. signe (ad hoc) et vérifie la signature ;
# 4. autotest en arm64 et, si Rosetta est présent, en x86_64 ;
# 5. fabrique dist/SectorRig-<version>-macos-universal.dmg et l'essaie (package_macos_dmg.sh).
set -euo pipefail
cd "$(dirname "$0")"

err() { echo "[ERREUR] $*" >&2; exit 1; }
info() { echo "[INFO] $*"; }

VERSION=$(sed -n 's/^project(SectorRig VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
[[ -n "$VERSION" ]] || err "Version introuvable dans CMakeLists.txt"
W=dist/universal
rm -rf "$W"
mkdir -p "$W/arm64" "$W/x86_64"
for a in arm64 x86_64; do
    [[ -f "dist/SectorRig-$a.app.tar.gz" ]] || err "dist/SectorRig-$a.app.tar.gz absent"
    tar -xzf "dist/SectorRig-$a.app.tar.gz" -C "$W/$a"
done

info "Fusion arm64 + x86_64"
python3 tools/macos/make_universal.py "$W/arm64/SectorRig.app" "$W/x86_64/SectorRig.app" "$W/SectorRig.app" || err "Fusion impossible."
APP="$W/SectorRig.app"
EXE="$APP/Contents/MacOS/SectorRig"

info "Contrôle : chaque binaire contient les deux architectures"
n=0
while read -r f; do
    archs=$(lipo -archs "$f")
    [[ "$archs" == *arm64* && "$archs" == *x86_64* ]] || err "$f : architectures « $archs »"
    n=$((n + 1))
done < <(find "$APP" -type f -exec sh -c 'file -b "$1" | grep -q "Mach-O" && echo "$1"' _ {} \;)
info "$n binaires universels (arm64 + x86_64)."
lipo -info "$EXE"

info "Signature ad hoc"
codesign --force --deep --sign - "$APP" || err "Signature impossible."
codesign --verify --deep --strict "$APP" || err "Signature invalide."

selftest() {   # $1 : préfixe (vide ou « arch -x86_64 »), $2 : application, $3 : rapport
    set +e
    $1 "$2/Contents/MacOS/SectorRig" --selftest "$3"
    local c=$?
    set -e
    cat "$3" 2>/dev/null || true
    return $c
}

info "Autotest natif ($(uname -m))"
selftest "" "$APP" "$W/selftest-native.txt" || err "Autotest natif en échec."
if arch -x86_64 /usr/bin/true 2>/dev/null; then
    info "Autotest Intel (x86_64, via Rosetta)"
    selftest "arch -x86_64" "$APP" "$W/selftest-x86_64.txt" || err "Autotest x86_64 en échec."
    grep -q "Architecture: 64 bits" "$W/selftest-x86_64.txt" || err "Rapport x86_64 incomplet."
else
    echo "::warning title=Rosetta absent::Autotest x86_64 de l'application universelle non exécuté (la version x86_64 seule a été testée sur Mac Intel)."
fi

./package_macos_dmg.sh "$APP" universal
