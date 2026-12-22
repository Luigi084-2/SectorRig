#!/usr/bin/env bash
# Builds SectorRig on Linux (Fedora, Ubuntu / Debian) with the system's packages, then runs the tests.
# Usage: ./build_linux.sh            (Release, in build/linux)
#        ./build_linux.sh --debug    (Debug, in build/linux-debug)
set -euo pipefail
cd "$(dirname "$0")"

BUILD_TYPE=Release
BUILD_DIR=build/linux
if [[ "${1:-}" == "--debug" ]]; then BUILD_TYPE=Debug; BUILD_DIR=build/linux-debug; fi

err() { echo "[ERROR] $*" >&2; exit 1; }
info() { echo "[INFO] $*"; }

suggest_packages() {
    if command -v dnf >/dev/null 2>&1; then
        echo "  sudo dnf install cmake ninja-build gcc-c++ qt6-qtbase-devel alsa-lib-devel fluidsynth-devel libsndfile-devel zlib-ng-compat-devel pkgconf python3"
    elif command -v apt-get >/dev/null 2>&1; then
        echo "  sudo apt install cmake ninja-build g++ qt6-base-dev libasound2-dev libfluidsynth-dev libsndfile1-dev zlib1g-dev pkg-config libxkbcommon-dev libgl1-mesa-dev python3"
    else
        echo "  Install CMake, Ninja, a C++20 compiler, Qt 6 (Widgets, Network), ALSA and FluidSynth (development packages)."
    fi
}

command -v cmake >/dev/null 2>&1 || { echo "[ERROR] CMake not found. Packages to install:"; suggest_packages; exit 1; }
command -v c++ >/dev/null 2>&1 || { echo "[ERROR] No C++ compiler. Packages to install:"; suggest_packages; exit 1; }
GENERATOR=()
if command -v ninja >/dev/null 2>&1; then GENERATOR=(-G Ninja); fi

info "Configuration ($BUILD_TYPE) in $BUILD_DIR"
if ! cmake -S . -B "$BUILD_DIR" "${GENERATOR[@]}" -DCMAKE_BUILD_TYPE="$BUILD_TYPE"; then
    echo "[ERROR] Configuration failed: Qt 6, ALSA or FluidSynth missing? Packages to install:"
    suggest_packages
    exit 1
fi

info "Build"
cmake --build "$BUILD_DIR" --parallel || err "Build failed."

info "Tests"
QT_QPA_PLATFORM=offscreen ctest --test-dir "$BUILD_DIR" --output-on-failure || err "Some tests failed."

echo "[OK] Program: $BUILD_DIR/sectorrig"
