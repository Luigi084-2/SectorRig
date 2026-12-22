# Triplet vcpkg de SectorRig pour macOS x86_64 : bibliothèques partagées (Qt LGPL), macOS 14.4 minimum
# (minimum de Qt 6.12). Les deux architectures sont compilées séparément puis fusionnées en une
# application universelle (tools/macos/make_universal.py).
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE dynamic)
set(VCPKG_CMAKE_SYSTEM_NAME Darwin)
set(VCPKG_OSX_ARCHITECTURES x86_64)
set(VCPKG_OSX_DEPLOYMENT_TARGET 14.4)
set(VCPKG_BUILD_TYPE release)
