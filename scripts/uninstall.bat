@echo off
setlocal EnableExtensions

net session >nul 2>&1
if %errorLevel% neq 0 (
    echo Requesting Administrator privileges to unregister REAC_ASIO.dll...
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
    echo [ERROR] Could not find REAC_ASIO.dll to unregister.
    pause
    exit /b 1
)

echo Unregistering Roland REAC ASIO: "%DLL_PATH%"
regsvr32 /u /s "%DLL_PATH%"
if %errorLevel% neq 0 (
    echo [ERROR] regsvr32 /u failed with code %errorLevel%.
    pause
    exit /b %errorLevel%
)

echo [OK] Roland REAC ASIO removed from HKLM\SOFTWARE\ASIO\Roland REAC ASIO.
pause
