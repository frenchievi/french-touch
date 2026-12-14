# Builds the player archive attached to a GitHub release:
#   <Name>-<version>.zip
#     install.cmd, uninstall.cmd, install.ps1, README.txt, SHA256SUMS.txt
#     mods\<Name>.dll
#     mods\<Name>\*.ftp
# and the release notes <Name>-<version>-notes.md (release\NOTES.md filled with the release\CHANGELOG.md
# section of that version, the voice cast from CREDITS.md and the checksums).
#   powershell -ExecutionPolicy Bypass -File scripts\package_release.ps1 -Version 0.2.0 [-Dist dir] [-NotesOnly]
# -NotesOnly rewrites the notes of an already built (and published) zip, without touching it.
param([Parameter(Mandatory = $true)][string]$Version, [string]$Name = 'french-touch', [string]$Dist = '', [switch]$NotesOnly)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$dist = if ($Dist) { $Dist } else { Join-Path $root 'dist' }
$dll = Join-Path $dist "$Name.dll"
$stage = Join-Path $dist "release\$Name-$Version"
$zip = Join-Path $dist "$Name-$Version.zip"
if ($NotesOnly) {
    if (-not (Test-Path $zip) -or -not (Test-Path (Join-Path $stage 'SHA256SUMS.txt'))) { throw "no built $Name-$Version.zip to write notes for" }
    $sums = Get-Content (Join-Path $stage 'SHA256SUMS.txt')
} else {
    $patches = Get-ChildItem (Join-Path $dist 'patches') -Filter *.ftp -ErrorAction SilentlyContinue | Where-Object { $_.Name -notlike '*.LOCAL.ftp' }
    if (-not (Test-Path $dll)) { throw 'no DLL: run dll\build.ps1 first' }
    if (-not $patches) { throw 'no patch in dist\patches: run tools\build_scene.py first' }

    if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
    New-Item -ItemType Directory -Force (Join-Path $stage "mods\$Name") | Out-Null
    Copy-Item $dll (Join-Path $stage 'mods')
    $patches | ForEach-Object { Copy-Item $_.FullName (Join-Path $stage "mods\$Name") }
    foreach ($f in 'install.ps1', 'install.cmd', 'uninstall.cmd') { Copy-Item (Join-Path $root "installer\$f") $stage }
    (Get-Content (Join-Path $root 'release\README.txt') -Raw -Encoding UTF8).Replace('{VERSION}', $Version).Replace('{NAME}', $Name) |
        Out-File (Join-Path $stage 'README.txt') -Encoding utf8

    $sums = Get-ChildItem $stage -Recurse -File | Where-Object { $_.Name -ne 'README.txt' } | ForEach-Object {
        '{0}  {1}' -f (Get-FileHash $_.FullName -Algorithm SHA256).Hash.ToLower(), $_.FullName.Substring($stage.Length + 1)
}
$sums | Out-File (Join-Path $stage 'SHA256SUMS.txt') -Encoding ascii

if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path (Join-Path $stage '*') -DestinationPath $zip
Write-Host "archive: $zip"
$sums | ForEach-Object { Write-Host "  $_" }
}

$log = Get-Content (Join-Path $root 'release\CHANGELOG.md') -Raw -Encoding UTF8
$m = [regex]::Match($log, "(?ms)^## $([regex]::Escape($Version)) - ([^\r\n]+)\r?\n(.*?)(?=^## |\z)")
if (-not $m.Success) { throw "no '## $Version - <title>' section in release\CHANGELOG.md" }
$title = "French Touch $Version - $($m.Groups[1].Value.Trim())"
$credits = Get-Content (Join-Path $root 'CREDITS.md') -Raw -Encoding UTF8
$cast = [regex]::Match($credits, '(?ms)^## Voice cast\r?\n(.*?)(?=^## |\z)').Groups[1].Value.Trim()
$all = @("$((Get-FileHash $zip -Algorithm SHA256).Hash.ToLower())  $Name-$Version.zip") + $sums
$notes = (Get-Content (Join-Path $root 'release\NOTES.md') -Raw -Encoding UTF8).
    Replace('{CHANGES}', "# $title`n`n" + $m.Groups[2].Value.Trim()).Replace('{CAST}', "Voice cast:`n`n$cast").
    Replace('{CHECKSUMS}', ($all -join "`n")).Replace('{VERSION}', $Version).Replace('{NAME}', $Name)
$out = Join-Path $dist "$Name-$Version-notes.md"
[IO.File]::WriteAllText($out, $notes.Replace("`r`n", "`n"), (New-Object Text.UTF8Encoding $false))
Write-Host "release title: $title"
Write-Host "release notes: $out"
