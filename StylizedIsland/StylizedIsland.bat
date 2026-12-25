@echo off
rem ============================================================
rem StylizedIsland one-click launcher
rem   1) kill any running StylizedIsland.exe (avoid file lock)
rem   2) rebuild Release via build.ps1
rem   3) launch bin\StylizedIsland.exe (extra args forwarded)
rem Usage:
rem   StylizedIsland.bat                 (default Orbit demo)
rem   StylizedIsland.bat --demo-nav      (follow camera + E toggle boat)
rem   StylizedIsland.bat --test-device-lost
rem ============================================================
setlocal
cd /d "%~dp0"

echo [launcher] killing old StylizedIsland.exe ...
taskkill /F /IM StylizedIsland.exe >NUL 2>&1
rem wait until the process really exits (handles released, max 5s),
rem otherwise dxcompiler.dll stays locked and the DXC copy step fails
set tries=0
:waitloop
timeout /t 1 /nobreak >NUL
tasklist /FI "IMAGENAME eq StylizedIsland.exe" 2>NUL | find /I "StylizedIsland.exe" >NUL
if not "%ERRORLEVEL%"=="0" goto waitdone
set /a tries+=1
if %tries% LSS 5 goto waitloop
:waitdone

echo [launcher] rebuilding Release ...
powershell -NoProfile -ExecutionPolicy Bypass -File ".\build.ps1" -Configuration Release
if errorlevel 1 (
    echo [launcher] BUILD FAILED.
    pause
    exit /b 1
)

echo [launcher] launching StylizedIsland.exe %* ...
rem switch console to UTF-8 so the game's Chinese log lines display correctly
chcp 65001 >NUL
start "" /D "%~dp0bin" "%~dp0bin\StylizedIsland.exe" %*
echo [launcher] done.
endlocal
