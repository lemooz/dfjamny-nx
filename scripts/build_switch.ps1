# Def Jam: Fight for NY NX — Windows 11 Build Wrapper
# Compiles the Nintendo Switch NRO (deko3d, ARM64) using devkitPro MSYS2 (no WSL2 required).
param(
    [switch]$LTO,
    [int]$Jobs = 6
)
$ErrorActionPreference = "Stop"
$bash = "C:\devkitPro\msys2\usr\bin\bash.exe"
if (-not (Test-Path $bash)) {
    throw "devkitPro MSYS2 not found at $bash. Install devkitPro with devkitA64, libnx, and deko3d."
}
$root = (Resolve-Path (Split-Path -Parent $PSScriptRoot)).Path
$msysRoot = "/" + $root.Substring(0, 1).ToLower() + $root.Substring(2).Replace("\", "/")
$ltoFlag = if ($LTO) { "1" } else { "0" }

$cmd = "cd '$msysRoot' && LTO=$ltoFlag JOBS=$Jobs ./scripts/build_switch_win.sh"
Write-Host "Running: $cmd"
& $bash -lc $cmd
if ($LASTEXITCODE -ne 0) { throw "Switch build failed with exit code $LASTEXITCODE" }

$nro = Join-Path $root "build-switch-dk\defjam_recomp.nro"
$dst = Join-Path $root "docs\release\defjamx.nro"
if (Test-Path $nro) {
    Copy-Item $nro $dst -Force
    Write-Host "Built & staged NRO -> $dst ($((Get-Item $dst).Length) bytes)"
}
