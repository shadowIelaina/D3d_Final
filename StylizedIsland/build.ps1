param(
    [ValidateSet("Debug", "Release")] [string]$Configuration = "Debug",
    [switch]$Run
)

# StylizedIsland build script (MSVC / MSBuild). ASCII only on purpose:
# Windows PowerShell 5 mis-decodes BOM-less UTF-8 scripts.
$ErrorActionPreference = "Stop"

$root = Split-Path -Parent $MyInvocation.MyCommand.Definition
$proj = Join-Path $root "StylizedIsland.vcxproj"
$outDir = Join-Path $root "bin"

# ---- locate MSBuild -------------------------------------------------------
$msbuild = $null
$vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
if (Test-Path $vswhere) {
    # -products * also finds Build Tools installed outside the default C: drive
    $found = & $vswhere -all -products * -latest -requires Microsoft.Component.MSBuild -find "MSBuild\**\Bin\MSBuild.exe" 2>$null
    if ($found) { $msbuild = (@($found) | Where-Object { $_ -notmatch '\\amd64\\' } | Select-Object -First 1) }
}
if (-not $msbuild) {
    # VS may live on D:/E: (this project was developed on a machine with D:\...\BuildTools)
    $editions = @("Community", "Professional", "Enterprise", "BuildTools")
    $drives = @("C:", "D:", "E:")
    $candidates = @()
    foreach ($d in $drives) {
        foreach ($e in $editions) {
            $candidates += "$d\Program Files\Microsoft Visual Studio\2022\$e\MSBuild\Current\Bin\MSBuild.exe"
        }
    }
    foreach ($c in $candidates) { if (Test-Path $c) { $msbuild = $c; break } }
}
if (-not $msbuild) { throw "MSBuild.exe not found. Install Visual Studio 2022 with the C++ workload." }
Write-Host "[build] MSBuild : $msbuild"
Write-Host "[build] Project : $proj ($Configuration|x64)"

& $msbuild $proj /nologo /m /v:minimal /p:Configuration=$Configuration /p:Platform=x64
if ($LASTEXITCODE -ne 0) { throw "MSBuild failed with exit code $LASTEXITCODE" }

# ---- deploy DXC runtime from the Windows SDK ------------------------------
$dxc = Get-ChildItem "C:\Program Files (x86)\Windows Kits\10\Bin\*\x64\dxcompiler.dll" -ErrorAction SilentlyContinue |
       Sort-Object FullName -Descending | Select-Object -First 1
if ($dxc) {
    Copy-Item $dxc.FullName $outDir -Force
    $dxil = Join-Path $dxc.DirectoryName "dxil.dll"
    if (Test-Path $dxil) { Copy-Item $dxil $outDir -Force }
    Write-Host "[build] DXC      : $($dxc.DirectoryName)"
} else {
    Write-Warning "dxcompiler.dll not found in Windows SDK; runtime shader compile will fail."
}

Write-Host "[build] Output   : $(Join-Path $outDir 'StylizedIsland.exe')"

if ($Run) {
    Push-Location $root
    try { & (Join-Path $outDir "StylizedIsland.exe") } finally { Pop-Location }
}
