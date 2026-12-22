@echo off
setlocal EnableDelayedExpansion
rem Builds SectorRig on Windows with Visual Studio 2022 and vcpkg (Qt 6), then runs the tests.
where cmake >nul 2>nul || (echo [ERROR] CMake not found in PATH. & exit /b 1)
if "%VCPKG_ROOT%"=="" (echo [ERROR] VCPKG_ROOT is not set. Install vcpkg and set VCPKG_ROOT. & exit /b 1)
if not exist "%VCPKG_ROOT%\vcpkg.exe" (echo [ERROR] vcpkg.exe not found in %VCPKG_ROOT%. & exit /b 1)

echo [INFO] Configuration (the first time, vcpkg builds Qt: several tens of minutes)
cmake --preset windows || (echo [ERROR] Configuration failed. & exit /b 1)

echo [INFO] Release build
cmake --build build\windows --config Release --parallel || (echo [ERROR] Build failed. & exit /b 1)

echo [INFO] Tests
ctest --test-dir build\windows -C Release --output-on-failure
if errorlevel 1 (
    rem Failed tests run again alone, with their own output and exit code.
    for %%F in (build\windows\Testing\Temporary\LastTestsFailed*.log) do (
        for /f "usebackq tokens=2 delims=:" %%T in ("%%F") do (
            echo ===== %%T run alone
            build\windows\Release\%%T.exe -v1 2>&1
            echo [INFO] %%T : exit code !ERRORLEVEL!
        )
    )
    echo [ERROR] Some tests failed.
    exit /b 1
)

echo [OK] Program: build\windows\Release\sectorrig.exe
endlocal
