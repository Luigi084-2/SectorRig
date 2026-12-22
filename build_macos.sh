#!/usr/bin/env bash
# Builds SectorRig on macOS (one architecture) with vcpkg (Qt 6), then runs the tests.
# Usage: VCPKG_ROOT=~/vcpkg ./build_macos.sh [arm64|x86_64]      (default: the machine's architecture)
# Result: build/macos-<arch>/SectorRig.app (not standalone: see package_macos.sh for the application to ship).
#
# Qt is built by vcpkg for macOS 14.4 at least (triplets/<arch>-osx-sectorrig.cmake): the first build takes
# about an hour, then vcpkg's binary cache is reused.
set -euo pipefail
cd "$(dirname "$0")"

err() { echo "[ERROR] $*" >&2; exit 1; }
info() { echo "[INFO] $*"; }

ARCH="${1:-$(uname -m)}"
case "$ARCH" in
    arm64) TRIPLET=arm64-osx-sectorrig ;;
    x86_64) TRIPLET=x64-osx-sectorrig ;;
    *) err "Unknown architecture: $ARCH (arm64 or x86_64)" ;;
esac
[[ "$(uname -s)" == "Darwin" ]] || err "This script is for macOS."
[[ -n "${VCPKG_ROOT:-}" && -f "$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" ]] \
    || err "VCPKG_ROOT must point to an installed vcpkg (git clone https://github.com/microsoft/vcpkg ; ./vcpkg/bootstrap-vcpkg.sh)."
command -v cmake >/dev/null || err "CMake not found (brew install cmake)."
command -v ninja >/dev/null || err "Ninja not found (brew install ninja)."

BUILD_DIR="build/macos-$ARCH"
info "Configuration ($ARCH, triplet $TRIPLET, macOS 14.4 minimum) in $BUILD_DIR"
cmake -S . -B "$BUILD_DIR" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" \
    -DVCPKG_OVERLAY_TRIPLETS="$PWD/triplets" \
    -DVCPKG_TARGET_TRIPLET="$TRIPLET" \
    -DVCPKG_HOST_TRIPLET="$TRIPLET" \
    -DVCPKG_INSTALLED_DIR="$PWD/vcpkg_installed" \
    -DCMAKE_OSX_ARCHITECTURES="$ARCH" \
    -DCMAKE_OSX_DEPLOYMENT_TARGET=14.4 \
    || err "Configuration failed (see above; vcpkg logs in $VCPKG_ROOT/buildtrees)."

info "Build"
cmake --build "$BUILD_DIR" --parallel || err "Build failed."

info "Tests"
QT_QPA_PLATFORM=offscreen ctest --test-dir "$BUILD_DIR" --output-on-failure || err "Some tests failed."

[[ -x "$BUILD_DIR/SectorRig.app/Contents/MacOS/SectorRig" ]] || err "SectorRig.app not found in $BUILD_DIR."
file "$BUILD_DIR/SectorRig.app/Contents/MacOS/SectorRig"
info "Built and tested: $BUILD_DIR/SectorRig.app ($ARCH)"
