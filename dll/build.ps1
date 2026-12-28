# Builds <Name>.dll with MinGW-w64 (MSYS2), and optionally runs the offline test.
#   powershell -ExecutionPolicy Bypass -File dll\build.ps1 [-Version 0.2.1] [-Test] [-Dist dir] [-Work dir] [-Scene ch01-cs01]
# -Test needs <work>\<scene>\bank_original.awc and bank_dub.awc and <dist>\patches\<scene>-audio-*.ftp,
# all produced by tools\build_scene.py. A scene with speech lines (<scene>-lines-*.ftp) also gets each of
# them tested, from <work>\<scene>\lines-<offset>\.
param([string]$Name = 'french-touch', [string]$Version = 'dev', [switch]$Test, [string]$Dist = '', [string]$Work = '',
      [string]$Scene = 'ch01-cs01')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$gcc = (Get-Command gcc -ErrorAction SilentlyContinue).Source
if (-not $gcc) { $gcc = 'C:\msys64\mingw64\bin\gcc.exe' }
if (-not (Test-Path $gcc)) { throw "gcc not found: install MSYS2, then 'pacman -S mingw-w64-x86_64-gcc'" }
$env:PATH = (Split-Path -Parent $gcc) + ';' + $env:PATH

$dist = if ($Dist) { $Dist } else { Join-Path $root 'dist' }
New-Item -ItemType Directory -Force $dist | Out-Null
& $gcc -O2 -Wall -shared "-DFT_VERSION=\`"$Version\`"" -o (Join-Path $dist "$Name.dll") (Join-Path $PSScriptRoot 'mod.c') -static-libgcc '-Wl,--kill-at'
if ($LASTEXITCODE -ne 0) { throw 'DLL build failed' }
Write-Host "built $dist\$Name.dll ($Version)"

if ($Test) {
    $t = Join-Path $dist 'test'
    if (Test-Path $t) { Remove-Item -Recurse -Force $t }
    New-Item -ItemType Directory -Force (Join-Path $t "mods\$Name") | Out-Null
    & $gcc -O2 -Wall -o (Join-Path $t 'test_ft.exe') (Join-Path $PSScriptRoot 'tests\test_ft.c')
    if ($LASTEXITCODE -ne 0) { throw 'test build failed' }
    Copy-Item (Join-Path $dist "$Name.dll") (Join-Path $t 'mods')
    $ftp = Get-ChildItem (Join-Path $dist 'patches') -Filter "$Scene-audio-*.ftp" | Select-Object -First 1
    if (-not $ftp) { throw "no $Scene-audio-*.ftp in $dist\patches" }
    Copy-Item $ftp.FullName (Join-Path $t "mods\$Name")
    $off = '0x' + ($ftp.BaseName -split '-')[-1]          # <scene>-audio-<archive>-<offset>
    $w = Join-Path $(if ($Work) { $Work } else { Join-Path $root 'work' }) $Scene
    & (Join-Path $t 'test_ft.exe') (Join-Path $t "mods\$Name.dll") (Join-Path $t 'story000.rpf') `
        (Join-Path $w 'bank_original.awc') (Join-Path $w 'bank_dub.awc') $off
    $code = $LASTEXITCODE
    Get-Content (Join-Path $t "mods\$Name.log") -TotalCount 8
    Remove-Item -Force (Join-Path $t 'story000.rpf')
    if ($code -ne 0) { throw 'test failed' }

    # same reads, with NtClose and NtReadFile already hooked by another product (E9 jump)
    & $gcc -O2 -Wall -o (Join-Path $t 'test_chain.exe') (Join-Path $PSScriptRoot 'tests\test_chain.c')
    if ($LASTEXITCODE -ne 0) { throw 'test build failed' }
    Write-Host "`nwith another hook on NtClose and NtReadFile"
    & (Join-Path $t 'test_chain.exe') (Join-Path $t "mods\$Name.dll") (Join-Path $t 'story000.rpf') `
        (Join-Path $w 'bank_original.awc') (Join-Path $w 'bank_dub.awc') $off | Select-Object -Last 5
    $code = $LASTEXITCODE
    Remove-Item -Force (Join-Path $t 'story000.rpf')
    if ($code -ne 0) { throw 'chain test failed' }

    # speech lines: one at a time, alone in the mods folder
    $lines = @(Get-ChildItem (Join-Path $dist 'patches') -Filter "$Scene-lines-*.ftp")
    if ($lines) {
        & $gcc -O2 -Wall -o (Join-Path $t 'test_move.exe') (Join-Path $PSScriptRoot 'tests\test_move.c') -lpsapi
        if ($LASTEXITCODE -ne 0) { throw 'test build failed' }
    }
    foreach ($l in $lines) {
        Remove-Item (Join-Path $t "mods\$Name\*")
        Copy-Item $l.FullName (Join-Path $t "mods\$Name")
        $loff = ($l.BaseName -split '-')[-1]
        $lw = Join-Path $w "lines-$loff"
        $moved = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($l.FullName), 0, 8) -eq 'FTPATCH2'
        Write-Host "`n$($l.Name)$(if ($moved) { ' (moved entry)' })"
        if ($moved) {
            & (Join-Path $t 'test_move.exe') (Join-Path $t "mods\$Name.dll") (Join-Path $t 'story000.rpf') `
                (Join-Path $lw 'bank_original.awc') (Join-Path $lw 'bank_dub.awc') $l.FullName
        } else {
            & (Join-Path $t 'test_ft.exe') (Join-Path $t "mods\$Name.dll") (Join-Path $t 'story000.rpf') `
                (Join-Path $lw 'bank_original.awc') (Join-Path $lw 'bank_dub.awc') "0x$loff"
        }
        $code = $LASTEXITCODE
        Remove-Item -Force (Join-Path $t 'story000.rpf') -ErrorAction SilentlyContinue
        if ($code -ne 0) { throw "test failed: $($l.Name)" }
    }
}
