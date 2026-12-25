@echo off
setlocal EnableExtensions
rem ============================================================
rem  StylizedIsland one-click launcher (double-click this file)
rem    step 1: build Release via StylizedIsland\build.ps1 (MSBuild)
rem    step 2: run StylizedIsland\bin\StylizedIsland.exe
rem  Default launch passes --demo-ui so the route C nav overlay
rem  (compass / prompt / event banners / M sea chart / fog / pins)
rem  is visible right away with its demo data source.
rem  Options (can be combined, e.g. /buildonly /plain):
rem    /plain       launch WITHOUT --demo-ui (M7 baseline view)
rem                 aliases: /base /no-demo
rem    /demo        launch with --demo-ui (already the default)
rem    /buildonly   compile only, do not launch
rem    /help        show this usage and exit
rem  NOTE: keep this file ASCII-only. cmd.exe mis-parses UTF-8 text.
rem ============================================================
set "ROOT=%~dp0"
set "PROJ=%ROOT%StylizedIsland"
title StylizedIsland Launcher

rem Tip: if the window title starts with "Select" (localized "Xuan Ze"), the
rem console is in mark mode: a mouse click paused everything. Press Esc.

set "BUILDONLY="
set "DEMO=1"

:parse
if "%~1"=="" goto :parsed
if /I "%~1"=="/buildonly" set "BUILDONLY=1"
if /I "%~1"=="/demo" set "DEMO=1"
if /I "%~1"=="/demo-ui" set "DEMO=1"
if /I "%~1"=="/plain" set "DEMO="
if /I "%~1"=="/base" set "DEMO="
if /I "%~1"=="/no-demo" set "DEMO="
if /I "%~1"=="/help" goto :usage
if /I "%~1"=="/-h" goto :usage
if /I "%~1"=="-h" goto :usage
if /I "%~1"=="/?" goto :usage
shift
goto :parse

:usage
echo Usage: "%~nx0" [/plain] [/demo] [/buildonly] [/help]
echo   (no option)  build Release and launch WITH --demo-ui (route C nav demo)
echo   /plain       launch WITHOUT --demo-ui (M7 baseline; aliases /base /no-demo)
echo   /demo        launch with --demo-ui (same as the default)
echo   /buildonly   compile Release only, do not launch
echo   /help        show this message
exit /b 0

:parsed

if not exist "%PROJ%\build.ps1" (
    echo [ERROR] Cannot find "%PROJ%\build.ps1".
    echo         Keep this .bat in the repository root next to the StylizedIsland folder.
    pause
    exit /b 1
)

echo [1/2] Building StylizedIsland (Release)...
echo       (if the title says "Select", press Esc: the console was paused by a click)

rem kill any running instance first: it locks dxcompiler.dll (breaks the DXC
rem copy step) and sharing island.log with a second instance crashes on start
taskkill /F /IM StylizedIsland.exe >nul 2>&1
set /a tries=0
:waitkill
timeout /t 1 /nobreak >nul
tasklist /FI "IMAGENAME eq StylizedIsland.exe" 2>nul | find /I "StylizedIsland.exe" >nul
if errorlevel 1 goto killdone
set /a tries+=1
if %tries% LSS 5 goto waitkill
:killdone

powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%PROJ%\build.ps1" -Configuration Release
if errorlevel 1 (
    echo.
    echo [ERROR] Build failed. Read the messages above.
    pause
    exit /b 1
)

if defined BUILDONLY (
    echo [OK] Build finished: "%PROJ%\bin\StylizedIsland.exe"
    exit /b 0
)

if not exist "%PROJ%\bin\StylizedIsland.exe" (
    echo [ERROR] Missing "%PROJ%\bin\StylizedIsland.exe".
    pause
    exit /b 1
)

set "EXE_ARGS="
if defined DEMO set "EXE_ARGS=--demo-ui"

if defined DEMO (
    echo [2/2] Starting StylizedIsland with --demo-ui - route C nav overlay demo...
    echo       M = sea chart, Esc = close chart / quit, F1 = toggle HUD
    echo       run launcher with /plain to start the M7 baseline view instead
) else (
    echo [2/2] Starting StylizedIsland - M7 baseline view, no overlay demo...
)
rem UTF-8 console: the game's Chinese stdout/log lines render correctly
chcp 65001 >nul
pushd "%PROJ%"
"bin\StylizedIsland.exe" %EXE_ARGS%
set "CODE=%ERRORLEVEL%"
popd

if not "%CODE%"=="0" (
    echo.
    echo [WARN] StylizedIsland exited with code %CODE%. Log tail:
    rem island.log is UTF-8: switch the console codepage before dumping it,
    rem otherwise Chinese lines render as mojibake under the default GBK codepage
    chcp 65001 >nul
    type "%PROJ%\island.log" 2>nul
    chcp 936 >nul
    pause
)
exit /b %CODE%
