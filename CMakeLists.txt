cmake_minimum_required(VERSION 3.25)
project(Ritournelle VERSION 1.0.0 LANGUAGES C CXX)
# Label shown to the user (title, About, installer, file names). Raise both lines for each release.
set(RITOURNELLE_VERSION_LABEL "1.0")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 99)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(MSVC)
    # Sources in UTF-8 (accents in comments, translations): without /utf-8, MSVC reads them as Windows-1252.
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:/utf-8>)
endif()
if(WIN32)
    enable_language(RC)
endif()

# For a build without any MIDI or audio system (continuous integration of the layers below the interface only).
option(RITOURNELLE_DUMMY_MIDI "Build RtMidi without any MIDI system (tests only)" OFF)
option(RITOURNELLE_DUMMY_AUDIO "Add miniaudio's silent \"null\" output (tests only)" OFF)
# The sound bank GeneralUser GS is downloaded when the project is configured (see below).
option(RITOURNELLE_DOWNLOAD_SOUNDS "Download the GeneralUser GS sound bank (32 MB) when configuring" ON)

find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets Network Test)
find_package(Threads REQUIRED)

# --- Third-party code kept in the repository (see THIRD_PARTY.md) ---
# labsupport (BSD-2-Clause): the protocol of the MiniLab 3 and 37 and of the KeyLab family (display, lights, controls).
file(GLOB LABSUPPORT_SOURCES CONFIGURE_DEPENDS third_party/labsupport/src/*.c)
add_library(labsupport STATIC ${LABSUPPORT_SOURCES})
target_include_directories(labsupport PUBLIC third_party/labsupport/include PRIVATE third_party/labsupport/src)
set_target_properties(labsupport PROPERTIES C_STANDARD 99 POSITION_INDEPENDENT_CODE ON)

# RtMidi 6.0.0 (MIT-like): MIDI ports on Linux (ALSA), macOS (CoreMIDI) and Windows (Windows MM).
add_library(rtmidi STATIC third_party/rtmidi/RtMidi.cpp third_party/rtmidi/RtMidi.h)
target_include_directories(rtmidi PUBLIC third_party/rtmidi)
# Port names as the system gives them (no number added by RtMidi): src/device/MidiPorts.cpp reads them.
target_compile_definitions(rtmidi PUBLIC RTMIDI_DO_NOT_ENSURE_UNIQUE_PORTNAMES)
if(RITOURNELLE_DUMMY_MIDI)
    target_compile_definitions(rtmidi PUBLIC __RTMIDI_DUMMY__)
elseif(WIN32)
    target_compile_definitions(rtmidi PUBLIC __WINDOWS_MM__)
    target_link_libraries(rtmidi PUBLIC winmm)
elseif(APPLE)
    target_compile_definitions(rtmidi PUBLIC __MACOSX_CORE__)
    target_link_libraries(rtmidi PUBLIC "-framework CoreMIDI" "-framework CoreAudio" "-framework CoreFoundation")
else()
    find_package(ALSA REQUIRED)
    target_compile_definitions(rtmidi PUBLIC __LINUX_ALSA__)
    target_link_libraries(rtmidi PUBLIC ALSA::ALSA Threads::Threads)
endif()

# sfizz 1.2.3 (BSD-2-Clause): the SFZ player, for sample libraries (cmake/Sfizz.cmake), used by SfzSynth.
include(cmake/Sfizz.cmake)
ritournelle_add_sfizz()

# miniaudio 0.11.26 (public domain / MIT-0): the sound output. WASAPI then DirectSound on Windows, Core Audio on
# macOS, PulseAudio (PipeWire too) then ALSA on Linux, those libraries being loaded at run time.
add_library(miniaudio STATIC third_party/miniaudio/miniaudio.c third_party/miniaudio/miniaudio.h)
target_include_directories(miniaudio PUBLIC third_party/miniaudio)
set_target_properties(miniaudio PROPERTIES C_STANDARD 99 POSITION_INDEPENDENT_CODE ON)
if(RITOURNELLE_DUMMY_AUDIO)
    target_compile_definitions(miniaudio PRIVATE MA_ENABLE_NULL)
endif()
if(APPLE)
    # Frameworks linked here rather than loaded at run time (the application bundle is then complete).
    target_compile_definitions(miniaudio PRIVATE MA_NO_RUNTIME_LINKING)
    target_link_libraries(miniaudio PUBLIC "-framework CoreFoundation" "-framework CoreAudio" "-framework AudioToolbox")
elseif(UNIX)
    target_link_libraries(miniaudio PUBLIC Threads::Threads ${CMAKE_DL_LIBS} m)
endif()

# FluidSynth (LGPL-2.1-or-later): the synthesizer. Windows and macOS: the CMake package of vcpkg. Linux: pkg-config
# (Fedora: fluidsynth-devel, Ubuntu / Debian: libfluidsynth-dev); not the distributions' CMake package, which also
# demands the fluidsynth program (another package) and stops the configuration when it is not installed.
if(WIN32 OR APPLE)
    find_package(FluidSynth CONFIG REQUIRED)
    set(RITOURNELLE_FLUIDSYNTH FluidSynth::libfluidsynth)
    message(STATUS "FluidSynth ${FluidSynth_VERSION} (CMake package)")
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(FLUIDSYNTH REQUIRED IMPORTED_TARGET fluidsynth>=2.2)
    set(RITOURNELLE_FLUIDSYNTH PkgConfig::FLUIDSYNTH)
    message(STATUS "FluidSynth ${FLUIDSYNTH_VERSION} (pkg-config)")
endif()

# libsndfile (LGPL-2.1-or-later): writing recordings as FLAC, Ogg Opus and MP3 (with libFLAC, libogg, libopus,
# LAME and mpg123). Windows and macOS: vcpkg's CMake package. Linux: pkg-config (Fedora: libsndfile-devel,
# Ubuntu / Debian: libsndfile1-dev); a format the distribution's build lacks is shown as unavailable.
if(WIN32 OR APPLE)
    find_package(SndFile CONFIG REQUIRED)
    set(RITOURNELLE_SNDFILE SndFile::sndfile)
    message(STATUS "libsndfile ${SndFile_VERSION} (CMake package)")
else()
    pkg_check_modules(SNDFILE REQUIRED IMPORTED_TARGET sndfile>=1.1)
    set(RITOURNELLE_SNDFILE PkgConfig::SNDFILE)
    message(STATUS "libsndfile ${SNDFILE_VERSION} (pkg-config)")
endif()

# zlib: reading compressed MusicXML (.mxl, a zip). Windows and macOS: vcpkg; Linux: the distribution's
# (Fedora: zlib-ng-compat-devel, Ubuntu / Debian: zlib1g-dev).
find_package(ZLIB REQUIRED)

# GeneralUser GS v2.0.3 by S. Christian Collins (free licence: third_party/generaluser-gs/LICENSE.txt): the sounds.
# Downloaded once into the build folder from a fixed commit of its GitHub repository, checked by its SHA-256,
# then copied next to the executable (sounds/) after each build; the packaging scripts take it from there.
# Without network the build goes on, and Ritournelle says that it has no sounds.
set(RITOURNELLE_SOUNDS_DIR ${CMAKE_BINARY_DIR}/sounds)
set(GUGS_FILE ${RITOURNELLE_SOUNDS_DIR}/GeneralUser-GS.sf2)
set(GUGS_SHA256 9575028c7a1f589f5770fccc8cff2734566af40cd26ed836944e9a5152688cfe)
set(GUGS_URL https://raw.githubusercontent.com/mrbumpy409/GeneralUser-GS/684543d5e5efaef08d02be50dcda8d552478fa60/GeneralUser-GS.sf2)
configure_file(third_party/generaluser-gs/LICENSE.txt ${RITOURNELLE_SOUNDS_DIR}/GeneralUser-GS-LICENSE.txt COPYONLY)
if(EXISTS ${GUGS_FILE})
    file(SHA256 ${GUGS_FILE} _gugs_hash)
    if(NOT _gugs_hash STREQUAL GUGS_SHA256)
        message(WARNING "${GUGS_FILE}: unexpected content, downloaded again")
        file(REMOVE ${GUGS_FILE})
    endif()
endif()
if(RITOURNELLE_DOWNLOAD_SOUNDS AND NOT EXISTS ${GUGS_FILE})
    message(STATUS "Downloading the GeneralUser GS sound bank (32 MB)")
    file(DOWNLOAD ${GUGS_URL} ${GUGS_FILE}.part STATUS _gugs_status TLS_VERIFY ON INACTIVITY_TIMEOUT 60)
    list(GET _gugs_status 0 _gugs_code)
    set(_gugs_hash "")
    if(_gugs_code EQUAL 0)
        file(SHA256 ${GUGS_FILE}.part _gugs_hash)
    endif()
    if(_gugs_hash STREQUAL GUGS_SHA256)
        file(RENAME ${GUGS_FILE}.part ${GUGS_FILE})
    else()
        file(REMOVE ${GUGS_FILE}.part)
        message(WARNING "The GeneralUser GS sound bank could not be downloaded (${_gugs_status}${_gugs_hash}): "
                        "Ritournelle will have no sounds. Configure again with network access.")
    endif()
endif()

# --- Device layer without Qt: port names, identity, display text (tested without a device) ---
add_library(rt_device_core STATIC
    src/device/MidiPorts.cpp src/device/MidiPorts.h
    src/device/Identity.cpp src/device/Identity.h
    src/device/OledText.cpp src/device/OledText.h
    src/device/DeviceState.cpp src/device/DeviceState.h)
target_include_directories(rt_device_core PUBLIC src)
target_link_libraries(rt_device_core PUBLIC labsupport)

# --- Core (Qt Core, no GUI): version, updates, languages ---
configure_file(src/core/Version.h.in ${CMAKE_BINARY_DIR}/generated/core/Version.h @ONLY)
add_library(rt_core STATIC
    src/core/UpdateInfo.cpp src/core/UpdateInfo.h
    src/core/Languages.cpp src/core/Languages.h
    src/core/TsTranslator.cpp src/core/TsTranslator.h)
target_include_directories(rt_core PUBLIC src ${CMAKE_BINARY_DIR}/generated)
target_link_libraries(rt_core PUBLIC Qt6::Core)

# Ritournelle 80s: synthesizer sounds of the 1980s, computed at build time by tools/synthbank (no download, our
# own work under the GPL like the rest). A small program, built first, writes the SoundFont bank.
add_executable(make_80s_bank tools/synthbank/make_80s_bank.cpp)
# Out of the folder of the executables: the packages take every program from there.
set_target_properties(make_80s_bank PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tools)
if(MSVC)
    target_compile_definitions(make_80s_bank PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
set(SYNTH80_FILE ${RITOURNELLE_SOUNDS_DIR}/Ritournelle-80s.sf2)
add_custom_command(OUTPUT ${SYNTH80_FILE}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${RITOURNELLE_SOUNDS_DIR}
    COMMAND make_80s_bank ${SYNTH80_FILE}
    DEPENDS make_80s_bank
    COMMENT "Computing the Ritournelle 80s sound bank"
    VERBATIM)
add_custom_target(synth80_bank ALL DEPENDS ${SYNTH80_FILE})

# --- The MiniLab seen by the application (Qt Core + RtMidi) ---
add_library(rt_device STATIC src/device/MiniLabDevice.cpp src/device/MiniLabDevice.h)
target_link_libraries(rt_device PUBLIC rt_device_core rtmidi Qt6::Core Qt6::Gui)

# --- Sound without Qt: synthesizer, sound list, sound output (tested without a sound card) ---
add_library(rt_audio_core STATIC
    src/audio/Synth.cpp src/audio/Synth.h
    src/audio/SfzSynth.cpp src/audio/SfzSynth.h
    src/audio/SfzLibrary.cpp src/audio/SfzLibrary.h
    src/audio/Sounds.cpp src/audio/Sounds.h
    src/audio/AudioOutput.cpp src/audio/AudioOutput.h
    src/audio/Looper.cpp src/audio/Looper.h src/audio/MidiTarget.h
    src/audio/Performance.cpp src/audio/Performance.h
    src/audio/Exporter.cpp src/audio/Exporter.h
    src/audio/MidiFile.cpp src/audio/MidiFile.h)
target_include_directories(rt_audio_core PUBLIC src)
target_link_libraries(rt_audio_core PUBLIC miniaudio ${RITOURNELLE_FLUIDSYNTH} ${RITOURNELLE_SNDFILE})
target_link_libraries(rt_audio_core PRIVATE sfizz::sfizz)   # SfzSynth

# --- The instrument seen by the application (Qt Core) ---
# --- Scores: the notes and how they are written (no Qt), then files read with Qt (MusicXML, .mxl with zlib) ---
add_library(rt_score STATIC src/score/Score.cpp src/score/Score.h)
target_link_libraries(rt_score PUBLIC rt_audio_core)

add_library(rt_audio STATIC src/audio/Engine.cpp src/audio/Engine.h src/audio/EngineProject.cpp src/audio/EngineLists.cpp
    src/audio/SfzCatalog.cpp src/audio/SfzCatalog.h
    src/score/ScoreFiles.cpp src/score/ScoreFiles.h src/score/Mutopia.cpp src/score/Mutopia.h)
target_link_libraries(rt_audio PUBLIC rt_audio_core rt_score Qt6::Core ZLIB::ZLIB)

# --- Application ---
add_executable(ritournelle WIN32 MACOSX_BUNDLE
    src/main.cpp
    src/ui/MainWindow.cpp src/ui/MainWindow.h
    src/ui/SurfaceView.cpp src/ui/SurfaceView.h
    src/ui/SoundPanel.cpp src/ui/SoundPanel.h
    src/ui/LoopPanel.cpp src/ui/LoopPanel.h
    src/ui/ExportDialog.cpp src/ui/ExportDialog.h
    src/ui/TrackView.cpp src/ui/TrackView.h
    src/ui/ScorePanel.cpp src/ui/ScorePanel.h
    src/ui/StaffView.cpp src/ui/StaffView.h
    src/ui/FallingView.cpp src/ui/FallingView.h
    src/ui/FreeLibraryDialog.cpp src/ui/FreeLibraryDialog.h
    src/ui/AudioOutputDialog.cpp src/ui/AudioOutputDialog.h
    src/ui/SfzDialog.cpp src/ui/SfzDialog.h
    src/ui/SfzLibraryDialog.cpp src/ui/SfzLibraryDialog.h
    src/ui/VuMeter.cpp src/ui/VuMeter.h
    src/ui/DiagnosticDialog.cpp src/ui/DiagnosticDialog.h
    src/ui/Dialogs.cpp src/ui/Dialogs.h
    src/ui/Translation.cpp src/ui/Translation.h
    src/ui/Updater.cpp src/ui/Updater.h
    src/resources/resources.qrc src/resources/scores.qrc)
if(WIN32)
    set(RC_ICON "${CMAKE_SOURCE_DIR}/src/resources/icons/ritournelle.ico")
    configure_file(src/resources/ritournelle.rc.in ${CMAKE_BINARY_DIR}/generated/ritournelle.rc @ONLY)
    target_sources(ritournelle PRIVATE ${CMAKE_BINARY_DIR}/generated/ritournelle.rc)
    target_compile_definitions(ritournelle PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(APPLE)
    # macOS: "Ritournelle.app" (icon, version, identifier, Retina display, languages).
    set(RITOURNELLE_ICNS ${CMAKE_SOURCE_DIR}/src/resources/icons/ritournelle.icns)
    target_sources(ritournelle PRIVATE ${RITOURNELLE_ICNS})
    set_source_files_properties(${RITOURNELLE_ICNS} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    set_target_properties(ritournelle PROPERTIES
        OUTPUT_NAME Ritournelle
        MACOSX_BUNDLE_INFO_PLIST ${CMAKE_SOURCE_DIR}/cmake/MacOSXBundleInfo.plist.in
        MACOSX_BUNDLE_BUNDLE_NAME Ritournelle
        MACOSX_BUNDLE_GUI_IDENTIFIER io.github.luigi084.ritournelle
        MACOSX_BUNDLE_ICON_FILE ritournelle.icns
        MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
        MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
        MACOSX_BUNDLE_INFO_STRING "Ritournelle ${RITOURNELLE_VERSION_LABEL}"
        MACOSX_BUNDLE_COPYRIGHT "Copyright (c) 2026 Luigi LAPLACE and contributors - GPL-3.0-or-later")
endif()
target_link_libraries(ritournelle PRIVATE rt_core rt_device rt_audio Qt6::Widgets Qt6::Network)

# The sound bank where the executable looks for it: sounds/ next to it (Windows, Linux build folder), or
# Contents/Resources/sounds in the macOS application.
if(APPLE)
    set(_sounds_dest "$<TARGET_BUNDLE_CONTENT_DIR:ritournelle>/Resources/sounds")
else()
    set(_sounds_dest "$<TARGET_FILE_DIR:ritournelle>/sounds")
endif()
add_dependencies(ritournelle synth80_bank)
add_custom_command(TARGET ritournelle POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${_sounds_dest}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SYNTH80_FILE}" "${_sounds_dest}/")
if(EXISTS ${GUGS_FILE})
    add_custom_command(TARGET ritournelle POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${GUGS_FILE}" "${RITOURNELLE_SOUNDS_DIR}/GeneralUser-GS-LICENSE.txt"
                "${_sounds_dest}/")
endif()

# Windows: the Qt display plugin next to the executable, so that it starts from the build folder.
if(WIN32)
    add_custom_command(TARGET ritournelle POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:ritournelle>/platforms"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:Qt6::QWindowsIntegrationPlugin>"
                "$<TARGET_FILE_DIR:ritournelle>/platforms/")
endif()

# --- Tests ---
enable_testing()
add_executable(test_device_core tests/test_device_core.cpp)
target_link_libraries(test_device_core PRIVATE rt_device_core)
add_test(NAME test_device_core COMMAND test_device_core)

add_executable(test_synth tests/test_synth.cpp)
target_link_libraries(test_synth PRIVATE rt_audio_core)
add_test(NAME test_synth COMMAND test_synth ${GUGS_FILE} ${SYNTH80_FILE})
add_dependencies(test_synth synth80_bank)

add_executable(test_looper tests/test_looper.cpp)
target_link_libraries(test_looper PRIVATE rt_audio_core)
add_test(NAME test_looper COMMAND test_looper)

add_executable(test_export tests/test_export.cpp)
target_link_libraries(test_export PRIVATE rt_audio_core)
add_test(NAME test_export COMMAND test_export ${GUGS_FILE})

# The whole engine and its projects: it plays a few notes, through miniaudio's silent output on a machine
# without a sound card (CI): only with that output compiled in.
if(RITOURNELLE_DUMMY_AUDIO)
    add_executable(test_project tests/test_project.cpp)
    target_link_libraries(test_project PRIVATE rt_audio Qt6::Core)
    add_dependencies(test_project synth80_bank)
    add_test(NAME test_project COMMAND test_project ${GUGS_FILE} ${SYNTH80_FILE} ${CMAKE_SOURCE_DIR}/data/sfz-catalog.json)
endif()

add_executable(test_scores tests/test_scores.cpp)
target_link_libraries(test_scores PRIVATE rt_audio Qt6::Core ZLIB::ZLIB)
add_test(NAME test_scores COMMAND test_scores ${CMAKE_SOURCE_DIR}/src/resources/scores)

add_executable(test_update tests/test_update.cpp)
target_link_libraries(test_update PRIVATE rt_core Qt6::Test)
add_test(NAME test_update COMMAND test_update)

add_executable(test_i18n tests/test_i18n.cpp ${CMAKE_SOURCE_DIR}/src/resources/resources.qrc)
target_link_libraries(test_i18n PRIVATE rt_core Qt6::Test)
add_test(NAME test_i18n COMMAND test_i18n)

add_executable(test_sfz tests/test_sfz.cpp)
target_link_libraries(test_sfz PRIVATE rt_audio_core sfizz::sfizz)
add_test(NAME test_sfz COMMAND test_sfz ${GUGS_FILE})

add_executable(test_sfzcatalog tests/test_sfzcatalog.cpp)
target_link_libraries(test_sfzcatalog PRIVATE rt_audio Qt6::Core ZLIB::ZLIB)
add_test(NAME test_sfzcatalog COMMAND test_sfzcatalog ${CMAKE_SOURCE_DIR}/data/sfz-catalog.json)

# labsupport's own test vectors (every byte of every message, checked against the device's measurements).
add_executable(test_labsupport third_party/labsupport/tests/test_labsupport.c)
target_link_libraries(test_labsupport PRIVATE labsupport)
target_include_directories(test_labsupport PRIVATE third_party/labsupport/src)
add_test(NAME test_labsupport COMMAND test_labsupport ${CMAKE_SOURCE_DIR}/third_party/labsupport/tests/vectors.txt)
add_test(NAME test_labsupport_transport COMMAND test_labsupport ${CMAKE_SOURCE_DIR}/third_party/labsupport/tests/vectors_transport.txt)

# Translations in step with the code (no placeholder lost): needs Python 3, skipped without it.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME translations COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/i18n/ts_tool.py check)
endif()
