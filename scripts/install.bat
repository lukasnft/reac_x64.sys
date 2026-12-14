@echo off
setlocal EnableExtensions

:: Check for Administrator privileges (required for HKLM\SOFTWARE\ASIO and HKCR\CLSID)
net session >nul 2>&1
if %errorLevel% neq 0 (
    echo Requesting Administrator privileges to register REAC_ASIO.dll...
    powershell -NoProfile -ExecutionPolicy Bypass -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
    exit /b
)

set "SCRIPT_DIR=%~dp0"
set "DLL_PATH=%SCRIPT_DIR%REAC_ASIO.dll"
if not exist "%DLL_PATH%" (
    if exist "%SCRIPT_DIR%..\build\Release\REAC_ASIO.dll" (
        set "DLL_PATH=%SCRIPT_DIR%..\build\Release\REAC_ASIO.dll"
    )
)

if not exist "%DLL_PATH%" (
    echo [ERROR] Could not find REAC_ASIO.dll next to install.bat or in ..\build\Release\
    pause
    exit /b 1
)

echo Registering Roland REAC ASIO (64-bit COM): "%DLL_PATH%"
regsvr32 /s "%DLL_PATH%"
if %errorLevel% neq 0 (
    echo [ERROR] regsvr32 failed with code %errorLevel%.
    pause
    exit /b %errorLevel%
)

echo [OK] Roland REAC ASIO registered under HKLM\SOFTWARE\ASIO\Roland REAC ASIO.
echo Make sure Npcap (https://npcap.com) is installed before starting your DAW.
pause
