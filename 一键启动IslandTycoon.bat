@echo off
setlocal EnableExtensions EnableDelayedExpansion
title IslandTycoon Launcher

rem NOTE: This file is intentionally pure ASCII. Do not add non-ASCII characters
rem or "chcp 65001": Windows cmd.exe misparses UTF-8 batch files and splits lines.

set "ROOT=%~dp0"
set "PROJDIR=%ROOT%d3d12book_2ed-main\Demos\IslandTycoon"
set "SLN=%PROJDIR%\IslandTycoon.sln"
set "VCXPROJ=%PROJDIR%\IslandTycoon.vcxproj"
set "WORKDIR=%ROOT%d3d12book_2ed-main"
set "EXE=%WORKDIR%\bin\IslandTycoon_debug64.exe"
set "D3DPKG=%PROJDIR%\packages\Microsoft.Direct3D.D3D12.1.614.1\build\native\Microsoft.Direct3D.D3D12.props"

echo ============================================
echo   IslandTycoon - Build and Run
echo ============================================
echo.

if not exist "%VCXPROJ%" (
    echo [ERROR] Project not found: %VCXPROJ%
    pause
    exit /b 1
)

rem ---------- 1. Locate MSBuild ----------
set "MSBUILD="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" (
    for /f "usebackq delims= tokens=*" %%i in (`"%VSWHERE%" -all -products * -requires Microsoft.Component.MSBuild -find MSBuild\**\Bin\MSBuild.exe 2^>nul`) do (
        if not defined MSBUILD if exist "%%i" set "MSBUILD=%%i"
    )
)

if not defined MSBUILD (
    for %%d in (C D E F) do (
        for %%v in (2022 2019) do (
            for %%e in ("\Program Files\Microsoft Visual Studio\%%v\*" "\Program Files (x86)\Microsoft Visual Studio\%%v\*") do (
                for /f "delims=" %%f in ('dir /b /ad "%%d:%%~e" 2^>nul') do (
                    if not defined MSBUILD if exist "%%d:%%~e\%%f\MSBuild\Current\Bin\MSBuild.exe" (
                        set "MSBUILD=%%d:%%~e\%%f\MSBuild\Current\Bin\MSBuild.exe"
                    )
                )
            )
        )
    )
)

if not defined MSBUILD (
    echo [ERROR] MSBuild not found.
    echo         Install Visual Studio 2022 Build Tools with the C++ desktop workload.
    pause
    exit /b 1
)
echo [1/3] MSBuild: %MSBUILD%

rem ---------- 2. Restore NuGet packages.config ----------
if not exist "%D3DPKG%" (
    echo [2/3] Restoring NuGet package Microsoft.Direct3D.D3D12 1.614.1 ...
    set "NUGETEXE="
    if exist "%VSWHERE%" (
        for /f "usebackq delims= tokens=*" %%n in (`"%VSWHERE%" -all -products * -find Common7\IDE\CommonExtensions\Microsoft\NuGet\NuGet.exe 2^>nul`) do (
            if not defined NUGETEXE if exist "%%n" set "NUGETEXE=%%n"
        )
    )
    if not defined NUGETEXE (
        for %%d in (C D E F) do (
            for %%v in (2022 2019) do (
                for %%e in ("\Program Files\Microsoft Visual Studio\%%v\*" "\Program Files (x86)\Microsoft Visual Studio\%%v\*") do (
                    for /f "delims=" %%f in ('dir /b /ad "%%d:%%~e" 2^>nul') do (
                        if not defined NUGETEXE if exist "%%d:%%~e\%%f\Common7\IDE\CommonExtensions\Microsoft\NuGet\NuGet.exe" (
                            set "NUGETEXE=%%d:%%~e\%%f\Common7\IDE\CommonExtensions\Microsoft\NuGet\NuGet.exe"
                        )
                    )
                )
            )
        )
    )
    if not defined NUGETEXE if exist "%PROJDIR%\Tools\nuget.exe" set "NUGETEXE=%PROJDIR%\Tools\nuget.exe"

    if not defined NUGETEXE (
        echo [INFO] NuGet.exe not found locally, trying to download ...
        if not exist "%PROJDIR%\Tools" mkdir "%PROJDIR%\Tools"
        powershell -NoProfile -ExecutionPolicy Bypass -Command "$ProgressPreference='SilentlyContinue'; Invoke-WebRequest -Uri 'https://dist.nuget.org/win-x86-commandline/latest/nuget.exe' -OutFile '%PROJDIR%\Tools\nuget.exe'"
        if exist "%PROJDIR%\Tools\nuget.exe" set "NUGETEXE=%PROJDIR%\Tools\nuget.exe"
    )
    if not defined NUGETEXE (
        echo [ERROR] NuGet.exe unavailable. Restore packages manually in Visual Studio.
        pause
        exit /b 1
    )
    echo [INFO] NuGet: !NUGETEXE!
    "!NUGETEXE!" restore "%SLN%" -PackagesDirectory "%PROJDIR%\packages" -NonInteractive
    if errorlevel 1 (
        echo [ERROR] NuGet restore failed. Check your network or restore in Visual Studio.
        pause
        exit /b 1
    )
) else (
    echo [2/3] NuGet dependency ready
)

rem ---------- 3. Build ----------
echo [3/3] Building Debug x64 ...
"%MSBUILD%" "%VCXPROJ%" /p:Configuration=Debug /p:Platform=x64 /m /nologo /v:minimal
if errorlevel 1 (
    echo.
    echo [ERROR] Build failed. See compiler messages above.
    pause
    exit /b 1
)

if not exist "%EXE%" (
    echo [ERROR] Build succeeded but executable not found: %EXE%
    pause
    exit /b 1
)

if /i "%~1"=="/buildonly" (
    echo.
    echo [OK] Build completed. Skipping launch ^(/buildonly^).
    endlocal
    exit /b 0
)

rem ---------- 4. Make DXC (dxcompiler.dll) available at runtime ----------
set "DXCDIR="
for %%d in (C D E F) do (
    for /f "delims=" %%v in ('dir /b /ad "%%d:\Program Files (x86)\Windows Kits\10\bin" 2^>nul') do (
        if not defined DXCDIR if exist "%%d:\Program Files (x86)\Windows Kits\10\bin\%%v\x64\dxcompiler.dll" (
            set "DXCDIR=%%d:\Program Files (x86)\Windows Kits\10\bin\%%v\x64"
        )
    )
)
if defined DXCDIR (
    set "PATH=!DXCDIR!;%PATH%"
    if not exist "%WORKDIR%\bin\dxcompiler.dll" copy /y "!DXCDIR!\dxcompiler.dll" "%WORKDIR%\bin\" >nul
)

rem ---------- 5. Run ----------
echo.
echo Starting IslandTycoon...
echo Controls: WASD move, Shift sprint, Mouse drag rotate, Esc quit
echo.
cd /d "%WORKDIR%"
"%EXE%"
set "GAMEEXIT=%ERRORLEVEL%"
if not "%GAMEEXIT%"=="0" (
    echo.
    echo [INFO] Program exited with code %GAMEEXIT%.
    echo        If code 5 appears instantly with no window, allow IslandTycoon_debug64.exe
    echo        in your antivirus / security software, then run this script again.
    echo        If a dialog titled "HR Failed" appeared, check the GPU driver.
    pause
)

endlocal
