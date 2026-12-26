cmake_minimum_required(VERSION 3.25)
project(SectorRig VERSION 0.10.0 LANGUAGES C CXX)
# Label shown to the user (title, About, installer, file names). Raise both lines for each release.
set(SECTORRIG_VERSION_LABEL "beta 0.10")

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
option(SECTORRIG_DUMMY_MIDI "Build RtMidi without any MIDI system (tests only)" OFF)
option(SECTORRIG_DUMMY_AUDIO "Add miniaudio's silent \"null\" output (tests only)" OFF)
# The sound bank GeneralUser GS is downloaded when the project is configured (see below).
option(SECTORRIG_DOWNLOAD_SOUNDS "Download the GeneralUser GS sound bank (32 MB) when configuring" ON)

find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets OpenGL OpenGLWidgets Network Test)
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
if(SECTORRIG_DUMMY_MIDI)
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
sectorrig_add_sfizz()

# miniaudio 0.11.26 (public domain / MIT-0): the sound output. WASAPI then DirectSound on Windows, Core Audio on
# macOS, PulseAudio (PipeWire too) then ALSA on Linux, those libraries being loaded at run time.
add_library(miniaudio STATIC third_party/miniaudio/miniaudio.c third_party/miniaudio/miniaudio.h)
target_include_directories(miniaudio PUBLIC third_party/miniaudio)
set_target_properties(miniaudio PROPERTIES C_STANDARD 99 POSITION_INDEPENDENT_CODE ON)
if(SECTORRIG_DUMMY_AUDIO)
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
    set(SECTORRIG_FLUIDSYNTH FluidSynth::libfluidsynth)
    message(STATUS "FluidSynth ${FluidSynth_VERSION} (CMake package)")
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(FLUIDSYNTH REQUIRED IMPORTED_TARGET fluidsynth>=2.2)
    set(SECTORRIG_FLUIDSYNTH PkgConfig::FLUIDSYNTH)
    message(STATUS "FluidSynth ${FLUIDSYNTH_VERSION} (pkg-config)")
endif()

# libsndfile (LGPL-2.1-or-later): writing recordings as FLAC, Ogg Opus and MP3 (with libFLAC, libogg, libopus,
# LAME and mpg123). Windows and macOS: vcpkg's CMake package. Linux: pkg-config (Fedora: libsndfile-devel,
# Ubuntu / Debian: libsndfile1-dev); a format the distribution's build lacks is shown as unavailable.
if(WIN32 OR APPLE)
    find_package(SndFile CONFIG REQUIRED)
    set(SECTORRIG_SNDFILE SndFile::sndfile)
    message(STATUS "libsndfile ${SndFile_VERSION} (CMake package)")
else()
    pkg_check_modules(SNDFILE REQUIRED IMPORTED_TARGET sndfile>=1.1)
    set(SECTORRIG_SNDFILE PkgConfig::SNDFILE)
    message(STATUS "libsndfile ${SNDFILE_VERSION} (pkg-config)")
endif()

# zlib: reading compressed MusicXML (.mxl, a zip). Windows and macOS: vcpkg; Linux: the distribution's
# (Fedora: zlib-ng-compat-devel, Ubuntu / Debian: zlib1g-dev).
find_package(ZLIB REQUIRED)

# GeneralUser GS v2.0.3 by S. Christian Collins (free licence: third_party/generaluser-gs/LICENSE.txt): the sounds.
# Downloaded once into the build folder from a fixed commit of its GitHub repository, checked by its SHA-256,
# then copied next to the executable (sounds/) after each build; the packaging scripts take it from there.
# Without network the build goes on, and SectorRig says that it has no sounds.
set(SECTORRIG_SOUNDS_DIR ${CMAKE_BINARY_DIR}/sounds)
set(GUGS_FILE ${SECTORRIG_SOUNDS_DIR}/GeneralUser-GS.sf2)
set(GUGS_SHA256 9575028c7a1f589f5770fccc8cff2734566af40cd26ed836944e9a5152688cfe)
set(GUGS_URL https://raw.githubusercontent.com/mrbumpy409/GeneralUser-GS/684543d5e5efaef08d02be50dcda8d552478fa60/GeneralUser-GS.sf2)
configure_file(third_party/generaluser-gs/LICENSE.txt ${SECTORRIG_SOUNDS_DIR}/GeneralUser-GS-LICENSE.txt COPYONLY)
if(EXISTS ${GUGS_FILE})
    file(SHA256 ${GUGS_FILE} _gugs_hash)
    if(NOT _gugs_hash STREQUAL GUGS_SHA256)
        message(WARNING "${GUGS_FILE}: unexpected content, downloaded again")
        file(REMOVE ${GUGS_FILE})
    endif()
endif()
if(SECTORRIG_DOWNLOAD_SOUNDS AND NOT EXISTS ${GUGS_FILE})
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
                        "SectorRig will have no sounds. Configure again with network access.")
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
set(SYNTH80_FILE ${SECTORRIG_SOUNDS_DIR}/Ritournelle-80s.sf2)
add_custom_command(OUTPUT ${SYNTH80_FILE}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${SECTORRIG_SOUNDS_DIR}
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
    src/audio/AsioDevice.cpp src/audio/AsioDevice.h src/audio/AsioSamples.h
    src/audio/Looper.cpp src/audio/Looper.h src/audio/MidiTarget.h
    src/audio/Performance.cpp src/audio/Performance.h
    src/audio/Exporter.cpp src/audio/Exporter.h
    src/audio/MidiFile.cpp src/audio/MidiFile.h)
target_include_directories(rt_audio_core PUBLIC src)
target_link_libraries(rt_audio_core PUBLIC miniaudio ${SECTORRIG_FLUIDSYNTH} ${SECTORRIG_SNDFILE})
target_link_libraries(rt_audio_core PRIVATE sfizz::sfizz)   # SfzSynth

# --- The rig: amplifiers, cabinets, pedals and their cables (C++ only, tested without a sound card) ---
# NeuralAmpModelerCore (MIT) with Eigen 3.4 (MPL-2.0) and nlohmann/json (MIT): captures (.nam), impulse responses.
file(GLOB_RECURSE NAM_SOURCES CONFIGURE_DEPENDS third_party/nam/NAM/*.cpp third_party/nam/NAM/*.c)
add_library(nam STATIC ${NAM_SOURCES})
target_include_directories(nam SYSTEM PUBLIC third_party/nam third_party/nam/nlohmann third_party/eigen)
target_include_directories(nam SYSTEM PRIVATE third_party/nam/NAM)
target_compile_definitions(nam PUBLIC NAM_ENABLE_A2_FAST EIGEN_MPL2_ONLY)
set_target_properties(nam PROPERTIES AUTOMOC OFF)
if(WIN32)
    # Steinberg's ASIO SDK 2.3.4, three headers, under the GPL version 3 (third_party/asio/LICENSE.txt).
    target_include_directories(rt_audio_core SYSTEM PUBLIC third_party/asio)
    target_link_libraries(rt_audio_core PUBLIC ole32 advapi32 user32)
endif()

add_library(rt_rig STATIC src/rig/Rig.cpp src/rig/Rig.h src/rig/Block.h src/rig/Dsp.h src/rig/Amps.cpp src/rig/Pedals.cpp src/rig/Voice.cpp src/rig/Tune.cpp src/rig/Tune.h src/rig/Delay.cpp src/rig/Delay.h src/rig/Eq.cpp src/rig/Eq.h src/rig/Strings.h src/rig/Nam.cpp src/rig/Tuner.cpp src/rig/Tuner.h)
target_include_directories(rt_rig PUBLIC src)
# Whole: its architectures register themselves, the linker would drop them.
target_link_libraries(rt_rig PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,nam>")
if(WIN32)
    target_compile_definitions(nam PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _USE_MATH_DEFINES)
endif()
if(MSVC)
    target_compile_options(nam PRIVATE $<$<CONFIG:Release>:/O2> /fp:fast /bigobj /W0)
    target_compile_options(rt_rig PRIVATE $<$<CONFIG:Release>:/O2>)
else()
    # Not -ffast-math for the rig itself: it checks for NaN (a broken capture must not reach the speakers).
    target_compile_options(nam PRIVATE $<$<CONFIG:Release>:-O3> -fno-math-errno -w)
    target_compile_options(rt_rig PRIVATE $<$<CONFIG:Release>:-O3> -fno-math-errno)
endif()

# --- The arrangement: tracks, clips, mixing desk, master (C++ only) ---
add_library(rt_arrange STATIC src/arrange/AudioLoop.cpp src/arrange/AudioLoop.h src/arrange/Arrange.cpp src/arrange/Arrange.h src/arrange/Wave.cpp src/arrange/Wave.h src/arrange/Loudness.h
    src/arrange/Album.cpp src/arrange/Album.h src/arrange/AlbumFiles.cpp src/arrange/AlbumFiles.h src/arrange/Vinyl.cpp src/arrange/Vinyl.h)
target_include_directories(rt_arrange PUBLIC src)
target_link_libraries(rt_arrange PUBLIC rt_rig PRIVATE ${SECTORRIG_SNDFILE})
if(NOT MSVC)
    target_compile_options(rt_arrange PRIVATE $<$<CONFIG:Release>:-O3> -fno-math-errno)
endif()

# --- The instrument seen by the application (Qt Core) ---
# --- Scores: the notes and how they are written (no Qt), then files read with Qt (MusicXML, .mxl with zlib) ---
add_library(rt_score STATIC src/score/Score.cpp src/score/Score.h)
target_link_libraries(rt_score PUBLIC rt_audio_core)

add_library(rt_audio STATIC src/audio/Engine.cpp src/audio/Engine.h src/audio/EngineProject.cpp src/audio/EngineLists.cpp src/audio/EngineRig.cpp src/audio/EngineArrange.cpp src/audio/AlbumStudio.cpp src/audio/AlbumStudio.h src/audio/VinylStudio.cpp src/audio/VinylStudio.h
    src/audio/SfzCatalog.cpp src/audio/SfzCatalog.h
    src/score/ScoreFiles.cpp src/score/ScoreFiles.h src/score/Mutopia.cpp src/score/Mutopia.h)
target_link_libraries(rt_audio PUBLIC rt_audio_core rt_score rt_rig rt_arrange Qt6::Core ZLIB::ZLIB)

# --- Application ---
add_executable(sectorrig WIN32 MACOSX_BUNDLE
    src/main.cpp
    src/ui/MainWindow.cpp src/ui/MainWindow.h
    src/ui/SurfaceView.cpp src/ui/SurfaceView.h
    src/ui/SoundPanel.cpp src/ui/SoundPanel.h
    src/ui/LoopPanel.cpp src/ui/LoopPanel.h
    src/ui/ExportDialog.cpp src/ui/ExportDialog.h
    src/ui/TrackView.cpp src/ui/TrackView.h
    src/ui/ScorePanel.cpp src/ui/ScorePanel.h
    src/ui/RigPanel.cpp src/ui/RigPanel.h
    src/ui/RigView.cpp src/ui/RigView.h
    src/ui/HomeView.cpp src/ui/HomeView.h
    src/ui/TunerView.cpp src/ui/TunerView.h
    src/ui/AudioLoopPanel.cpp src/ui/AudioLoopPanel.h
    src/ui/InstrumentModels.cpp src/ui/InstrumentModels.h
    src/ui/AlbumPanel.cpp src/ui/AlbumPanel.h src/ui/AlbumView.cpp src/ui/AlbumView.h src/ui/DiscFiles.h src/ui/VinylPanel.cpp src/ui/VinylPanel.h src/ui/VinylView.cpp src/ui/VinylView.h
    src/ui/ArrangePanel.cpp src/ui/ArrangePanel.h
    src/ui/TakesPanel.cpp src/ui/TakesPanel.h
    src/ui/MixHand.cpp src/ui/MixHand.h src/ui/EqView.cpp src/ui/EqView.h src/ui/FxWindow.cpp src/ui/FxWindow.h
    src/ui/TimelineView.cpp src/ui/TimelineView.h
    src/ui/Knob.cpp src/ui/Knob.h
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
    set(RC_ICON "${CMAKE_SOURCE_DIR}/src/resources/icons/sectorrig.ico")
    configure_file(src/resources/sectorrig.rc.in ${CMAKE_BINARY_DIR}/generated/sectorrig.rc @ONLY)
    target_sources(sectorrig PRIVATE ${CMAKE_BINARY_DIR}/generated/sectorrig.rc)
    target_compile_definitions(sectorrig PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(APPLE)
    # macOS: "SectorRig.app" (icon, version, identifier, Retina display, languages).
    set(SECTORRIG_ICNS ${CMAKE_SOURCE_DIR}/src/resources/icons/sectorrig.icns)
    target_sources(sectorrig PRIVATE ${SECTORRIG_ICNS})
    set_source_files_properties(${SECTORRIG_ICNS} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    set_target_properties(sectorrig PROPERTIES
        OUTPUT_NAME SectorRig
        MACOSX_BUNDLE_INFO_PLIST ${CMAKE_SOURCE_DIR}/cmake/MacOSXBundleInfo.plist.in
        MACOSX_BUNDLE_BUNDLE_NAME SectorRig
        MACOSX_BUNDLE_GUI_IDENTIFIER io.github.luigi084-2.sectorrig
        MACOSX_BUNDLE_ICON_FILE sectorrig.icns
        MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
        MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
        MACOSX_BUNDLE_INFO_STRING "SectorRig ${SECTORRIG_VERSION_LABEL}"
        MACOSX_BUNDLE_COPYRIGHT "Copyright (c) 2026 Luigi LAPLACE and contributors - GPL-3.0-or-later")
endif()
target_link_libraries(sectorrig PRIVATE rt_core rt_device rt_audio Qt6::Widgets Qt6::OpenGLWidgets Qt6::Network)

# The sound bank where the executable looks for it: sounds/ next to it (Windows, Linux build folder), or
# Contents/Resources/sounds in the macOS application.
if(APPLE)
    set(_sounds_dest "$<TARGET_BUNDLE_CONTENT_DIR:sectorrig>/Resources/sounds")
else()
    set(_sounds_dest "$<TARGET_FILE_DIR:sectorrig>/sounds")
endif()
add_dependencies(sectorrig synth80_bank)
add_custom_command(TARGET sectorrig POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${_sounds_dest}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SYNTH80_FILE}" "${_sounds_dest}/")
if(EXISTS ${GUGS_FILE})
    add_custom_command(TARGET sectorrig POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${GUGS_FILE}" "${SECTORRIG_SOUNDS_DIR}/GeneralUser-GS-LICENSE.txt"
                "${_sounds_dest}/")
endif()

# Windows: the Qt display plugin next to the executable, so that it starts from the build folder.
if(WIN32)
    add_custom_command(TARGET sectorrig POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:sectorrig>/platforms"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:Qt6::QWindowsIntegrationPlugin>"
                "$<TARGET_FILE_DIR:sectorrig>/platforms/")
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
if(SECTORRIG_DUMMY_AUDIO)
    add_executable(test_project tests/test_project.cpp)
    target_link_libraries(test_project PRIVATE rt_audio Qt6::Core)
    add_dependencies(test_project synth80_bank)
    add_test(NAME test_project COMMAND test_project ${GUGS_FILE} ${SYNTH80_FILE} ${CMAKE_SOURCE_DIR}/data/sfz-catalog.json)
endif()

add_executable(test_arrangement tests/test_arrangement.cpp)
target_link_libraries(test_arrangement PRIVATE rt_audio Qt6::Core)
add_test(NAME test_arrangement COMMAND test_arrangement ${GUGS_FILE})
add_executable(test_vinylstudio tests/test_vinylstudio.cpp)
target_link_libraries(test_vinylstudio PRIVATE rt_audio Qt6::Core)
add_test(NAME test_vinylstudio COMMAND test_vinylstudio)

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

add_executable(test_rig tests/test_rig.cpp)
target_link_libraries(test_rig PRIVATE rt_rig ${SECTORRIG_SNDFILE})
add_test(NAME test_rig COMMAND test_rig ${CMAKE_SOURCE_DIR}/tests/data/example.nam)

add_executable(test_asio tests/test_asio.cpp)
target_link_libraries(test_asio PRIVATE rt_audio_core)
if(MSVC)
    target_compile_definitions(test_asio PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
add_test(NAME test_asio COMMAND test_asio)

add_executable(test_tune tests/test_tune.cpp)
target_link_libraries(test_tune PRIVATE rt_rig)
add_test(NAME test_tune COMMAND test_tune)

add_executable(test_audioloop tests/test_audioloop.cpp)
target_link_libraries(test_audioloop PRIVATE rt_arrange Threads::Threads)
add_test(NAME test_audioloop COMMAND test_audioloop)
add_executable(test_together tests/test_together.cpp)
target_link_libraries(test_together PRIVATE rt_arrange rt_audio_core Threads::Threads)
add_test(NAME test_together COMMAND test_together)

add_executable(test_arrange tests/test_arrange.cpp)
target_link_libraries(test_arrange PRIVATE rt_arrange ${SECTORRIG_SNDFILE} Threads::Threads)
add_test(NAME test_arrange COMMAND test_arrange)
add_executable(test_album tests/test_album.cpp)
target_link_libraries(test_album PRIVATE rt_arrange ${SECTORRIG_SNDFILE} Threads::Threads)
add_test(NAME test_album COMMAND test_album)
add_executable(test_vinyl tests/test_vinyl.cpp)
target_link_libraries(test_vinyl PRIVATE rt_arrange Threads::Threads)
add_test(NAME test_vinyl COMMAND test_vinyl)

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
    # The download links of the README are those of this version.
    add_test(NAME readme COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/check_readme.py)
endif()
