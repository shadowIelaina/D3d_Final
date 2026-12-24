@echo off
setlocal EnableExtensions
rem ============================================================
rem  StylizedIsland one-click launcher (double-click this file)
rem    step 1: build Release via StylizedIsland\build.ps1 (MSBuild)
rem    step 2: run StylizedIsland\bin\StylizedIsland.exe
rem  Options:
rem    /buildonly   compile only, do not launch
rem  NOTE: keep this file ASCII-only. cmd.exe mis-parses UTF-8 text.
rem ============================================================
set "ROOT=%~dp0"
set "PROJ=%ROOT%StylizedIsland"
title StylizedIsland Launcher

rem Tip: if the window title starts with "Select" (localized "Xuan Ze"), the
rem console is in mark mode: a mouse click paused everything. Press Esc.

if not exist "%PROJ%\build.ps1" (
    echo [ERROR] Cannot find "%PROJ%\build.ps1".
    echo         Keep this .bat in the repository root next to the StylizedIsland folder.
    pause
    exit /b 1
)

echo [1/2] Building StylizedIsland (Release)...
echo       (if the title says "Select", press Esc: the console was paused by a click)
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%PROJ%\build.ps1" -Configuration Release
if errorlevel 1 (
    echo.
    echo [ERROR] Build failed. Read the messages above.
    pause
    exit /b 1
)

if /I "%~1"=="/buildonly" (
    echo [OK] Build finished: "%PROJ%\bin\StylizedIsland.exe"
    exit /b 0
)

if not exist "%PROJ%\bin\StylizedIsland.exe" (
    echo [ERROR] Missing "%PROJ%\bin\StylizedIsland.exe".
    pause
    exit /b 1
)

echo [2/2] Starting StylizedIsland...
pushd "%PROJ%"
"bin\StylizedIsland.exe"
set "CODE=%ERRORLEVEL%"
popd

if not "%CODE%"=="0" (
    echo.
    echo [WARN] StylizedIsland exited with code %CODE%. Log tail:
    type "%PROJ%\island.log" 2>nul
    pause
)
exit /b %CODE%
