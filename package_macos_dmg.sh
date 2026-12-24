#!/usr/bin/env bash
# Fabrique dist/SectorRig-<version>-macos-<sorte>.dmg (glisser SectorRig dans Applications), puis lance l'autotest de
# l'application depuis l'image montée.
#   ./package_macos_dmg.sh <SectorRig.app> <universal|intel>
# « intel » : la seule version x86_64, publiée en attendant l'universelle ; un Mac Apple Silicon la lance avec Rosetta 2.
set -euo pipefail
cd "$(dirname "$0")"

err() { echo "[ERREUR] $*" >&2; exit 1; }
info() { echo "[INFO] $*"; }

APP="${1:?application}"
KIND="${2:?universal ou intel}"
[[ -d "$APP" ]] || err "$APP absente"
VERSION=$(sed -n 's/^project(SectorRig VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
[[ -n "$VERSION" ]] || err "Version introuvable dans CMakeLists.txt"
W="dist/image-$KIND"
rm -rf "$W"

info "Image disque"
DMG="dist/SectorRig-$VERSION-macos-$KIND.dmg"
STAGE="$W/dmg"
mkdir -p "$STAGE"
cp -R "$APP" "$STAGE/SectorRig.app"
ln -s /Applications "$STAGE/Applications"
rm -f "$DMG"
hdiutil create -volname "SectorRig $VERSION" -srcfolder "$STAGE" -ov -format UDZO "$DMG" || err "hdiutil create a échoué."

info "Autotest depuis l'image montée"
MNT="$W/mnt"
mkdir -p "$MNT"
# hdiutil échoue parfois sur les machines de GitHub (« Resource temporarily unavailable ») : jusqu'à 5 essais.
attached=0
for i in 1 2 3 4 5; do
    if hdiutil attach "$DMG" -nobrowse -readonly -mountpoint "$MNT" >/dev/null; then attached=1; break; fi
    info "hdiutil attach : essai $i échoué, nouvel essai dans 10 s"
    sleep 10
done
[[ $attached -eq 1 ]] || err "Image disque illisible."
set +e
"$MNT/SectorRig.app/Contents/MacOS/SectorRig" --selftest "$W/selftest-dmg.txt"
code=$?
cat "$W/selftest-dmg.txt" 2>/dev/null || true
set -e
hdiutil detach "$MNT" >/dev/null || hdiutil detach -force "$MNT" >/dev/null || true
[[ $code -eq 0 ]] || err "L'application de l'image disque ne démarre pas."

ls -l "$DMG"
info "Prêt : $DMG"
