#!/usr/bin/env bash
# Makes the AppImage of SectorRig (one file for the Linux distributions of 2024 and later).
#   ./package_linux.sh
# 1. builds SectorRig and runs the tests (build_linux.sh);
# 2. gathers sectorrig, Qt and their dependencies in an AppDir (linuxdeploy + its Qt plugin);
# 3. makes dist/SectorRig-<version>-x86_64.AppImage;
# 4. checks that the AppImage starts (sectorrig --selftest), otherwise nothing is delivered.
# The linuxdeploy tools are downloaded from GitHub the first time (folder tools/linux).
set -euo pipefail

info() { echo "[INFO] $*"; }
err()  { echo "[ERROR] $*" >&2; exit 1; }

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$ROOT"
BUILD_DIR=build/linux
DIST="$ROOT/dist"
TOOLS="$ROOT/tools/linux"
ARCH="$(uname -m)"
[[ "$ARCH" == "x86_64" ]] || err "Architecture $ARCH not supported (x86_64 only)."

# --- 1. Build (incremental: a few seconds when nothing changed), only delivered if every test passes ---
if [[ -n "${SECTORRIG_PACKAGING:-}" ]] || grep -q "Makes the AppImage of SectorRig" build_linux.sh 2>/dev/null; then
    err "build_linux.sh contains the AppImage script (file overwritten?). Put the real build_linux.sh back."
fi
export SECTORRIG_PACKAGING=1
info "Build and tests (build_linux.sh)"
./build_linux.sh
VERSION_H="$BUILD_DIR/generated/core/Version.h"
[[ -f "$VERSION_H" ]] || err "Version file not found ($VERSION_H): run ./build_linux.sh"
LABEL="$(sed -n 's/.*SECTORRIG_VERSION_LABEL "\(.*\)".*/\1/p' "$VERSION_H")"
[[ -n "$LABEL" ]] || err "Unreadable version in $VERSION_H"
FILE_LABEL="$(echo "$LABEL" | sed 's/[^A-Za-z0-9.]\+/-/g; s/^-//; s/-$//')"
info "Version: $LABEL"

# --- 2. Tools (downloaded once) ---
mkdir -p "$TOOLS"
fetch() {   # fetch <file> <url>
    local f="$TOOLS/$1"
    if [[ ! -x "$f" ]]; then
        info "Downloading $1"
        if command -v curl >/dev/null; then curl -fL --retry 3 -o "$f.part" "$2" || err "Download failed: $2"
        elif command -v wget >/dev/null; then wget -O "$f.part" "$2" || err "Download failed: $2"
        else err "Neither curl nor wget: install curl."; fi
        mv "$f.part" "$f"
        chmod +x "$f"
    fi
}
fetch linuxdeploy-x86_64.AppImage \
    https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-x86_64.AppImage
fetch linuxdeploy-plugin-qt-x86_64.AppImage \
    https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/continuous/linuxdeploy-plugin-qt-x86_64.AppImage
# No FUSE needed on the machine that makes the AppImage.
export APPIMAGE_EXTRACT_AND_RUN=1
# No "strip": the one shipped with linuxdeploy is too old for the libraries of recent distributions
# (Fedora 44: section .relr.dyn), and the libraries of the packages are already stripped.
export NO_STRIP=1
# Recent patchelf: the Qt plugin ships patchelf 0.15 (2022), linuxdeploy a newer one (static), shared by both.
if [[ ! -x "$TOOLS/patchelf" ]]; then
    tmpx="$(mktemp -d)"
    (cd "$tmpx" && "$TOOLS/linuxdeploy-x86_64.AppImage" --appimage-extract usr/bin/patchelf >/dev/null 2>&1) || true
    [[ -x "$tmpx/squashfs-root/usr/bin/patchelf" ]] && cp "$tmpx/squashfs-root/usr/bin/patchelf" "$TOOLS/patchelf"
    rm -rf "$tmpx"
fi
if [[ -x "$TOOLS/patchelf" ]]; then
    export PATCHELF="$TOOLS/patchelf"
    info "patchelf: $("$PATCHELF" --version)"
fi
export PATH="$TOOLS:$PATH"

# qmake of Qt 6: the linuxdeploy Qt plugin uses it to find Qt's plugins.
QMAKE_BIN=""
for q in qmake6 qmake-qt6 /usr/lib64/qt6/bin/qmake /usr/lib/qt6/bin/qmake /usr/lib/x86_64-linux-gnu/qt6/bin/qmake; do
    if command -v "$q" >/dev/null 2>&1; then QMAKE_BIN="$(command -v "$q")"; break; fi
done
[[ -n "$QMAKE_BIN" ]] || err "qmake of Qt 6 not found. Fedora: sudo dnf install qt6-qtbase-devel   Ubuntu: sudo apt install qmake6"
export QMAKE="$QMAKE_BIN"
info "qmake: $QMAKE"

# --- 3. AppDir ---
APPDIR="$DIST/AppDir"
rm -rf "$APPDIR"
mkdir -p "$APPDIR" "$DIST" "$APPDIR/usr/share/doc/sectorrig"
# Qt TLS plugin (https for the update checks): copied on purpose, linuxdeploy adds its dependencies.
# The OpenSSL plugin loads the system's libssl at run time (present on every common distribution).
QT_PLUGIN_DIR="$("$QMAKE" -query QT_INSTALL_PLUGINS 2>/dev/null || true)"
if [[ -d "$QT_PLUGIN_DIR/tls" ]]; then
    mkdir -p "$APPDIR/usr/plugins/tls"
    cp "$QT_PLUGIN_DIR"/tls/*.so "$APPDIR/usr/plugins/tls/"
    info "Qt TLS plugin: $(ls "$APPDIR/usr/plugins/tls" | tr '\n' ' ')"
else
    info "WARNING: Qt TLS plugin not found ($QT_PLUGIN_DIR/tls): no https in the AppImage"
fi
cp LICENSE THIRD_PARTY.md "$APPDIR/usr/share/doc/sectorrig/" 2>/dev/null || true
# The sounds (GeneralUser GS and its licence, downloaded by CMake; Ritournelle 80s, computed at build time):
# SectorRig looks in ../share/sectorrig/sounds.
[[ -f "$BUILD_DIR/sounds/GeneralUser-GS.sf2" ]] || err "Sound bank missing ($BUILD_DIR/sounds/GeneralUser-GS.sf2): configure again with network access."
mkdir -p "$APPDIR/usr/share/sectorrig/sounds"
[[ -f "$BUILD_DIR/sounds/Ritournelle-80s.sf2" ]] || err "Sound bank missing ($BUILD_DIR/sounds/Ritournelle-80s.sf2): build again."
cp "$BUILD_DIR"/sounds/GeneralUser-GS.sf2 "$BUILD_DIR"/sounds/GeneralUser-GS-LICENSE.txt "$BUILD_DIR"/sounds/Ritournelle-80s.sf2 \
    "$APPDIR/usr/share/sectorrig/sounds/"
info "Sounds: $(du -sh "$APPDIR/usr/share/sectorrig/sounds" | cut -f1)"
DESKTOP="$DIST/sectorrig.desktop"
cat > "$DESKTOP" <<DESKTOP_EOF
[Desktop Entry]
Type=Application
Name=SectorRig
GenericName=Looper for Arturia keyboards
GenericName[fr]=Looper pour claviers Arturia
GenericName[de]=Looper für Arturia-Keyboards
GenericName[es]=Looper para teclados Arturia
GenericName[it]=Looper per tastiere Arturia
GenericName[pt_BR]=Looper para teclados Arturia
GenericName[ru]=Лупер для клавиатур Arturia
GenericName[zh_CN]=Arturia 键盘循环器
GenericName[ja]=Arturia キーボード用ルーパー
Comment=Play, loop and record with an Arturia keyboard (MiniLab, KeyLab: 25 to 88 keys)
Comment[fr]=Jouer, boucler et enregistrer avec un clavier Arturia (MiniLab, KeyLab : 25 à 88 touches)
Exec=sectorrig
Icon=sectorrig
Terminal=false
Categories=AudioVideo;Audio;Midi;
Keywords=MIDI;MiniLab;KeyLab;Arturia;looper;music;
DESKTOP_EOF
ICON="$DIST/sectorrig.png"
cp src/resources/icons/sectorrig.png "$ICON"   # 256 x 256

# xcb: X11 / XWayland display; offscreen: for the self-test without a screen.
export EXTRA_PLATFORM_PLUGINS="libqoffscreen.so"
OUT="$DIST/SectorRig-$FILE_LABEL-x86_64.AppImage"
rm -f "$OUT"
export LDAI_OUTPUT="$OUT"
export OUTPUT="$OUT"
export LINUXDEPLOY_OUTPUT_VERSION="$FILE_LABEL"
LOG="$DIST/linuxdeploy.log"
info "Assembling the AppImage (log: dist/linuxdeploy.log)"
if ! linuxdeploy-x86_64.AppImage --appdir "$APPDIR" \
        --executable "$BUILD_DIR/sectorrig" \
        --desktop-file "$DESKTOP" \
        --icon-file "$ICON" \
        --plugin qt \
        --output appimage >"$LOG" 2>&1; then
    tail -30 "$LOG" >&2
    err "linuxdeploy failed: see dist/linuxdeploy.log"
fi
# Depending on the version of linuxdeploy, the file may be made in the current folder.
if [[ ! -f "$OUT" ]]; then
    produced="$(ls -t ./*.AppImage 2>/dev/null | head -1 || true)"
    [[ -n "$produced" ]] && mv "$produced" "$OUT"
fi
[[ -f "$OUT" ]] || err "AppImage not made: see dist/linuxdeploy.log"
chmod +x "$OUT"

# --- 4. Self-test of the AppImage itself ---
REPORT="$DIST/selftest-linux.txt"
rm -f "$REPORT"
TESTLOG="$DIST/selftest-linux.log"
set +e
env -u LD_LIBRARY_PATH -u QT_PLUGIN_PATH QT_QPA_PLATFORM=offscreen "$OUT" --selftest "$REPORT" >"$TESTLOG" 2>&1
rc=$?
set -e
[[ -f "$REPORT" ]] && sed 's/^/    /' "$REPORT"
if [[ $rc -ne 0 ]]; then
    echo "----- output of the self-test (dist/selftest-linux.log) -----" >&2
    grep -v '^\*\*\*\*\|^$' "$TESTLOG" | tail -25 >&2 || true
    echo "----- libraries not found in the AppDir (ldd) -----" >&2
    LD_LIBRARY_PATH="$APPDIR/usr/lib" ldd "$APPDIR/usr/bin/sectorrig" 2>&1 | grep -i "not found" >&2 || echo "(none)" >&2
    err "Self-test of the AppImage failed (code $rc). Send the output above, dist/selftest-linux.log and dist/linuxdeploy.log"
fi
rm -rf "$APPDIR" "$DESKTOP" "$ICON"

size="$(du -h "$OUT" | cut -f1)"
echo
echo "[OK] AppImage: $OUT ($size)"
echo "     Once: right click > Properties > \"Executable\" (or chmod +x), then double-click to start SectorRig."
