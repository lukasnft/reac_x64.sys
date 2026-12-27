@echo off
setlocal EnableExtensions

where cmake >nul 2>&1
if %errorLevel% neq 0 (
    set "CMAKE_BIN_DIR="
    set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
    if exist "%VSWHERE%" (
        for /f "usebackq delims=" %%I in (`""%VSWHERE%" -version "[17.0,18.0)" -products * -requires Microsoft.VisualStudio.Component.VC.CMake.Project -property installationPath 2>nul"`) do (
            if exist "%%I\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" (
                set "CMAKE_BIN_DIR=%%I\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin"
            )
        )
    )
    if not defined CMAKE_BIN_DIR (
        for %%E in (Community Professional Enterprise BuildTools Preview) do (
            if exist "%ProgramFiles%\Microsoft Visual Studio\2022\%%E\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" (
                set "CMAKE_BIN_DIR=%ProgramFiles%\Microsoft Visual Studio\2022\%%E\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin"
            )
        )
    )
    if not defined CMAKE_BIN_DIR (
        if exist "%ProgramFiles%\CMake\bin\cmake.exe" set "CMAKE_BIN_DIR=%ProgramFiles%\CMake\bin"
    )
    if defined CMAKE_BIN_DIR (
        set "PATH=%CMAKE_BIN_DIR%;%PATH%"
    ) else (
        echo [ERROR] cmake.exe was not found on PATH or inside Visual Studio 2022.
        echo Open "Visual Studio Installer" -^> Modify VS 2022 -^> check "Desktop development with C++"
        echo and ensure "C++ CMake tools for Windows" is selected, or install CMake from https://cmake.org.
        exit /b 1
    )
)

echo Configuring Visual Studio 2022 x64 CMake build...
cmake -S "%~dp0.." -B "%~dp0..\build" -G "Visual Studio 17 2022" -A x64
if %errorLevel% neq 0 exit /b %errorLevel%

echo Building REAC_ASIO.dll, REACControlPanel.exe, reac_pcap_probe, and unit tests...
cmake --build "%~dp0..\build" --config Release
if %errorLevel% neq 0 exit /b %errorLevel%

echo Running C++20 unit tests...
ctest --test-dir "%~dp0..\build" -C Release --output-on-failure
if %errorLevel% neq 0 exit /b %errorLevel%

echo Copying binaries to dist-win64\...
if not exist "%~dp0..\dist-win64" mkdir "%~dp0..\dist-win64"
copy /Y "%~dp0..\build\Release\REAC_ASIO.dll" "%~dp0..\dist-win64\" >nul
copy /Y "%~dp0..\build\Release\REACControlPanel.exe" "%~dp0..\dist-win64\" >nul
copy /Y "%~dp0..\build\Release\reac_pcap_probe.exe" "%~dp0..\dist-win64\" >nul
copy /Y "%~dp0install.bat" "%~dp0..\dist-win64\" >nul
copy /Y "%~dp0uninstall.bat" "%~dp0..\dist-win64\" >nul

echo [OK] Build complete! Run dist-win64\install.bat as Administrator to register REAC_ASIO.dll.
