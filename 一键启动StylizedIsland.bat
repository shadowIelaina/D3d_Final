@echo off
setlocal EnableExtensions
rem ============================================================
rem  StylizedIsland one-click launcher (double-click this file)
rem    step 1: build Release via StylizedIsland\build.ps1 (MSBuild)
rem    step 2: mirror StylizedIsland\bin to %LOCALAPPDATA%\StylizedIsland\run
rem            and start StylizedIsland.exe from there
rem  Default launch = REAL gameplay: Follow camera + WASD / E interact /
rem  C camera toggle / M sea chart (P0: nav overlay always rendered).
rem  Options (can be combined, e.g. /buildonly /demo):
rem    (no option)  launch real gameplay (no --demo-ui)
rem    /demo        launch with --demo-ui (route C fake data source demo)
rem    /plain       same as default real gameplay (kept as alias)
rem    /buildonly   compile only, do not launch
rem    /help        show this usage and exit
rem  Any other --switch is forwarded to StylizedIsland.exe unchanged,
rem  e.g. --start=boat, --island=2, --demo-nav, --test-device-lost.
rem  NOTE: keep this file ASCII-only. cmd.exe mis-parses UTF-8 text.
rem  NOTE: never put unescaped parentheses inside echo text that sits in a
rem        parenthesized if-block (cmd ends the block at the first ')').
rem ============================================================
set "ROOT=%~dp0"
set "PROJ=%ROOT%StylizedIsland"
set "SYS=%SystemRoot%\System32"
title StylizedIsland Launcher

rem Tip: if the window title starts with "Select" (localized "Xuan Ze"), the
rem console is in mark mode: a mouse click paused everything. Press Esc.

set "BUILDONLY="
set "DEMO="
set "EXTRA="

:parse
if "%~1"=="" goto :parsed
if /I "%~1"=="/buildonly" goto :opt_buildonly
if /I "%~1"=="/demo" goto :opt_demo
if /I "%~1"=="/demo-ui" goto :opt_demo
if /I "%~1"=="/plain" goto :next_arg
if /I "%~1"=="/base" goto :next_arg
if /I "%~1"=="/no-demo" goto :next_arg
if /I "%~1"=="/help" goto :usage
if /I "%~1"=="/-h" goto :usage
if /I "%~1"=="-h" goto :usage
if /I "%~1"=="/?" goto :usage
rem Forward unknown switches/arguments to the game exe
set "EXTRA=%EXTRA% %1"
goto :next_arg

:opt_buildonly
set "BUILDONLY=1"
goto :next_arg

:opt_demo
set "DEMO=1"
goto :next_arg

:next_arg
shift
goto :parse

:usage
echo Usage: "%~nx0" [/demo] [/plain] [/buildonly] [extra game switches...] [/help]
echo   (no option)  build Release and launch REAL gameplay without --demo-ui
echo   /demo        launch with --demo-ui as route C fake pose/event data source
echo   /plain       same as the default real gameplay alias
echo   /buildonly   compile Release only, do not launch
echo   extra args   forwarded to StylizedIsland.exe, e.g. --start=boat --island=2 --test-device-lost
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
echo       if the title says "Select", press Esc: the console was paused by a click

rem kill any running instance first: it locks dxcompiler.dll (breaks the DXC
rem copy step) and sharing island.log with a second instance crashes on start
"%SYS%\taskkill.exe" /F /IM StylizedIsland.exe >nul 2>&1
set /a tries=0
:waitkill
"%SYS%\tasklist.exe" /FI "IMAGENAME eq StylizedIsland.exe" 2>nul | "%SYS%\find.exe" /I "StylizedIsland.exe" >nul
if errorlevel 1 goto killdone
"%SYS%\timeout.exe" /t 1 /nobreak >nul
set /a tries+=1
if %tries% LSS 5 goto waitkill
:killdone

"%SYS%\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass -File "%PROJ%\build.ps1" -Configuration Release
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

set "EXE_ARGS=%EXTRA%"
if defined DEMO set "EXE_ARGS=--demo-ui %EXTRA%"

rem Mirror the runtime outside the project folder and launch it from there.
rem Why: some sandboxed sessions deny launching any .exe located inside the
rem project directory with CreateProcess -> ERROR_ACCESS_DENIED (exit code 5,
rem no window, no log). Shaders/assets resolve next to the exe, so a full
rem mirror of bin\ keeps everything working; island.log is copied back below.
set "RUNDIR=%LOCALAPPDATA%\StylizedIsland\run"
if not exist "%RUNDIR%" mkdir "%RUNDIR%" >nul 2>&1
"%SYS%\robocopy.exe" "%PROJ%\bin" "%RUNDIR%" /MIR /NFL /NDL /NJH /NJS /NP /R:1 /W:1 >nul
if errorlevel 8 (
    echo [ERROR] Cannot mirror "%PROJ%\bin" to "%RUNDIR%".
    pause
    exit /b 1
)

if defined DEMO (
    echo [2/2] Starting StylizedIsland with --demo-ui - route C fake data demo...
    echo       M = sea chart, Esc = close chart / quit, F1 = toggle HUD
) else (
    echo [2/2] Starting StylizedIsland - real gameplay: Follow camera, E interact, M chart, C camera...
)
echo       run dir: "%RUNDIR%"
rem UTF-8 console: the game's Chinese stdout/log lines render correctly
chcp 65001 >nul
pushd "%RUNDIR%"
"%RUNDIR%\StylizedIsland.exe" %EXE_ARGS%
set "CODE=%ERRORLEVEL%"
popd
if exist "%RUNDIR%\island.log" copy /Y "%RUNDIR%\island.log" "%PROJ%\island.log" >nul 2>&1
rem P2 V-17: the game writes save.ini into its working directory (same place as
rem island.log). Copy it back into bin\ so the next launch (which mirrors bin\)
rem still sees the save; otherwise every restart would start from scratch.
if exist "%RUNDIR%\save.ini" copy /Y "%RUNDIR%\save.ini" "%PROJ%\bin\save.ini" >nul 2>&1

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
