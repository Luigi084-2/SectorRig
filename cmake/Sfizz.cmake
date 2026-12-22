# sfizz 1.2.3 (BSD-2-Clause, https://github.com/sfztools/sfizz): the SFZ player, built here as a static library
# with no audio or MIDI input of its own (SectorRig gives it the notes and takes the samples, as with
# FluidSynth). Its tree in third_party/sfizz is upstream's, trimmed only (third_party/sfizz/UPSTREAM-RITOURNELLE.txt);
# every setting it needs is made here, in a function so that none of them reaches the rest of SectorRig.
function(sectorrig_add_sfizz)
    get_filename_component(tree "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../third_party/sfizz" ABSOLUTE)
    # sfizz is built as upstream builds it, not with SectorRig's settings: its own C++ standard (C++14, C++17
    # with MSVC) with the compiler's extensions (it uses hexadecimal float literals, refused by a strict
    # -std=c++14: the first CI build failed so), its C code without SectorRig's strict C99, and no Qt moc or
    # rcc. Its header is included from SectorRig's C++20 (tests/test_sfz.cpp). Its cache entry
    # CMAKE_CXX_STANDARD=14 does not change SectorRig, whose own setting (a normal variable) hides it.
    unset(CMAKE_CXX_STANDARD)
    unset(CMAKE_CXX_STANDARD_REQUIRED)
    unset(CMAKE_CXX_EXTENSIONS)
    unset(CMAKE_C_STANDARD)
    set(CMAKE_AUTOMOC OFF)
    set(CMAKE_AUTORCC OFF)
    set(CMAKE_AUTOUIC OFF)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    # The library alone: no JACK client, renderer, plug-in, test, benchmark, libsndfile (its own WAV, FLAC,
    # Ogg Vorbis, AIFF and WavPack readers), git submodule check (the tree has no .git), link-time optimisation.
    foreach(option SFIZZ_JACK SFIZZ_RENDER SFIZZ_SHARED SFIZZ_BENCHMARKS SFIZZ_TESTS SFIZZ_DEMOS SFIZZ_DEVTOOLS
                   SFIZZ_USE_SNDFILE SFIZZ_GIT_SUBMODULE_CHECK ENABLE_LTO)
        set(${option} OFF CACHE BOOL "Set by SectorRig (cmake/Sfizz.cmake)" FORCE)
    endforeach()
    set(BUILD_TESTING OFF)
    # WavPack's assembly: not needed (WavPack samples are rare) and broken on Apple ARM (sfizz turns it off there
    # from the processor name, which is replaced below).
    set(WAVPACK_ENABLE_ASM OFF CACHE BOOL "Set by SectorRig (cmake/Sfizz.cmake)" FORCE)
    # macOS: one architecture per build (build_macos.sh). sfizz would give an Apple ARM build the 32-bit ARM flags
    # -mfpu=neon -mfloat-abi=hard; named "aarch64", it gets none and the portable code (NEON is the default there).
    if(APPLE)
        if(CMAKE_OSX_ARCHITECTURES STREQUAL "x86_64" OR (NOT CMAKE_OSX_ARCHITECTURES AND CMAKE_SYSTEM_PROCESSOR STREQUAL "x86_64"))
            set(PROJECT_SYSTEM_PROCESSOR "x86_64")
        else()
            set(PROJECT_SYSTEM_PROCESSOR "aarch64")
        endif()
    endif()
    add_subdirectory(${tree} ${CMAKE_BINARY_DIR}/third_party/sfizz EXCLUDE_FROM_ALL)
    # Windows: sfizz asks for the static C runtime (/MT) but Qt, vcpkg's x64-windows and SectorRig use the DLL
    # one (/MD); mixed, they do not link. Every target of the tree is given the DLL runtime.
    if(MSVC)
        set(dirs ${tree})
        while(dirs)
            list(POP_FRONT dirs dir)
            get_property(sub DIRECTORY ${dir} PROPERTY SUBDIRECTORIES)
            list(APPEND dirs ${sub})
            get_property(targets DIRECTORY ${dir} PROPERTY BUILDSYSTEM_TARGETS)
            foreach(t ${targets})
                get_target_property(type ${t} TYPE)
                if(NOT type STREQUAL "INTERFACE_LIBRARY" AND NOT type STREQUAL "UTILITY")
                    set_property(TARGET ${t} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
                endif()
            endforeach()
        endwhile()
    endif()
endfunction()
