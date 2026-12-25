param(
    [ValidateSet("Debug", "Release")] [string]$Configuration = "Debug",
    [switch]$Run
)

# StylizedIsland build script (MSVC / MSBuild). ASCII only on purpose:
# Windows PowerShell 5 mis-decodes BOM-less UTF-8 scripts.
$ErrorActionPreference = "Stop"

# ---- make the console ignore QuickEdit clicks -----------------------------
# With QuickEdit enabled, any click inside a cmd window puts the console into
# mark ("Select") mode and SUSPENDS whatever is running until Esc is pressed.
# That looks exactly like a hung build, so clear ENABLE_QUICK_EDIT_MODE on the
# shared console before running MSBuild. Failure here is harmless.
try {
    Add-Type -Namespace SiBuild -Name NativeConsole -MemberDefinition @"
[System.Runtime.InteropServices.DllImport("kernel32.dll", SetLastError = true)] public static extern System.IntPtr GetStdHandle(int nStdHandle);
[System.Runtime.InteropServices.DllImport("kernel32.dll", SetLastError = true)] public static extern bool GetConsoleMode(System.IntPtr hConsoleHandle, out uint lpMode);
[System.Runtime.InteropServices.DllImport("kernel32.dll", SetLastError = true)] public static extern bool SetConsoleMode(System.IntPtr hConsoleHandle, uint dwMode);
"@
    $hOut = [SiBuild.NativeConsole]::GetStdHandle(-11)
    [uint32]$mode = 0
    if ([SiBuild.NativeConsole]::GetConsoleMode($hOut, [ref]$mode)) {
        # keep ENABLE_EXTENDED_FLAGS set, drop ENABLE_QUICK_EDIT_MODE
        [uint32]$newMode = ([uint32]$mode -bor [uint32]0x0080) -band [uint32]0xFFFFFFBF
        if ($newMode -ne $mode) { [void][SiBuild.NativeConsole]::SetConsoleMode($hOut, $newMode) }
    }
} catch { }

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
# Tolerant copy: retry when target dll is locked by a running game instance;
# if a local copy already exists, skip with a warning instead of failing the build.
function Copy-DxcRuntime($src, $dstDir) {
    $dst = Join-Path $dstDir (Split-Path $src -Leaf)
    for ($i = 1; $i -le 3; $i++) {
        try { Copy-Item $src $dstDir -Force; return $true } catch {
            Start-Sleep -Seconds 1
        }
    }
    if (Test-Path $dst) {
        Write-Warning "$dst locked by running process; existing copy kept (non-fatal)"
        return $true
    }
    throw "Cannot copy $src (target locked and no local copy)"
}

$dxc = Get-ChildItem "C:\Program Files (x86)\Windows Kits\10\Bin\*\x64\dxcompiler.dll" -ErrorAction SilentlyContinue |
       Sort-Object FullName -Descending | Select-Object -First 1
if ($dxc) {
    Copy-DxcRuntime $dxc.FullName $outDir | Out-Null
    $dxil = Join-Path $dxc.DirectoryName "dxil.dll"
    if (Test-Path $dxil) { Copy-DxcRuntime $dxil $outDir | Out-Null }
    Write-Host "[build] DXC      : $($dxc.DirectoryName)"
} else {
    Write-Warning "dxcompiler.dll not found in Windows SDK; runtime shader compile will fail."
}

Write-Host "[build] Output   : $(Join-Path $outDir 'StylizedIsland.exe')"

if ($Run) {
    Push-Location $root
    try { & (Join-Path $outDir "StylizedIsland.exe") } finally { Pop-Location }
}
