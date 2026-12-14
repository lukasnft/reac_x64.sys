@echo off
setlocal EnableExtensions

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
