param([string]$Configuration = "Debug")

# Launch StylizedIsland from its own directory (relative paths: shaders/).
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $MyInvocation.MyCommand.Definition
$exe = Join-Path $root "bin\StylizedIsland.exe"
if (-not (Test-Path $exe)) { throw "Not built yet: $exe (run build.ps1 first)" }

Push-Location $root
try { & $exe } finally { Pop-Location }
