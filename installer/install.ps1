# Mod installer: copies mods\<name>.dll and mods\<name>\*.ftp, *.ftt into the mods folder of a game runner.
# The name comes from the DLL shipped next to this script.
#   install.cmd                    find runners on this PC and pick one
#   install.cmd -Path "<folder>"   use this runner folder, or the mods folder of any runner
#   install.cmd -All               install into every runner found
#   uninstall.cmd                  remove the mod (same options)
param([string]$Path = '', [switch]$All, [switch]$Uninstall, [switch]$Yes, [switch]$List)
$ErrorActionPreference = 'Stop'
$payload = Join-Path $PSScriptRoot 'mods'
$dll = Get-ChildItem -LiteralPath $payload -Filter *.dll -File -ErrorAction SilentlyContinue | Select-Object -First 1
$Name = if ($dll) { $dll.BaseName } else { '' }

function New-Runner($name, $root, $mods) {
    [pscustomobject]@{ Name = $name; Root = $root; Mods = $mods }
}

# MiniXS runs larp from the user profile: its mods live in %LOCALAPPDATA%\larp\mods, not next to the launcher.
$appLarp = Join-Path $env:LOCALAPPDATA 'larp'

function Get-Runner([string]$dir) {
    if (-not $dir) { return $null }
    if ((Split-Path -Leaf $dir) -ieq 'mods') {
        $r = Get-Runner (Split-Path -Parent $dir)
        if ($r -or -not (Test-Path -LiteralPath $dir -PathType Container)) { return $r }
        $dir = (Resolve-Path -LiteralPath $dir).Path.TrimEnd('\')
        return New-Runner 'mods folder' (Split-Path -Parent $dir) $dir   # a runner we do not know: trust its mods folder
    }
    if (-not (Test-Path -LiteralPath $dir -PathType Container)) { return $null }
    $dir = (Resolve-Path -LiteralPath $dir).Path.TrimEnd('\')
    $has = { param($f) Test-Path -LiteralPath (Join-Path $dir $f) -PathType Leaf }
    $hasLike = { param($f) [bool](Get-ChildItem -LiteralPath $dir -Filter $f -File -ErrorAction SilentlyContinue | Select-Object -First 1) }
    if ($dir -ieq $appLarp) { return New-Runner 'MiniXS (larp in AppData)' $dir (Join-Path $dir 'mods') }
    if (& $has 'vodka.exe') { return New-Runner 'VODKA' $dir (Join-Path $dir 'mods') }
    if ((& $hasLike 'MiniVI-Launcher*.exe') -or (& $hasLike 'MiniXS*.exe')) { return New-Runner 'MiniXS' $dir (Join-Path $appLarp 'mods') }
    if (& $has 'bin\MiniXS.exe') { return Get-Runner (Join-Path $dir 'bin') }
    if (& $has 'bin\larp.exe') { return New-Runner 'LarpCity (or a larp fork)' $dir (Join-Path $dir 'mods') }
    if (& $has 'larp.exe') {
        if ((Split-Path -Leaf $dir) -ieq 'bin') { return Get-Runner (Split-Path -Parent $dir) }
        return New-Runner 'larp' $dir (Join-Path $dir 'mods')
    }
    return $null
}

function Find-Runners {
    $skip = 'Windows', '$Recycle.Bin', 'System Volume Information', 'ProgramData', 'Recovery', 'PerfLogs'
    $roots = @(Split-Path -Parent $PSScriptRoot)
    $roots += Get-PSDrive -PSProvider FileSystem | Where-Object { $_.Root -and (Test-Path $_.Root) } | ForEach-Object { $_.Root }
    foreach ($f in 'Desktop', 'Downloads', 'Documents', 'Games') { $roots += Join-Path $env:USERPROFILE $f }
    $roots += Join-Path $env:LOCALAPPDATA 'Programs'
    $dirs = New-Object System.Collections.Generic.List[string]
    $late = @(if (Test-Path -LiteralPath $appLarp) { $appLarp })   # after the drives, so a MiniXS folder names it first
    foreach ($r in $roots | Select-Object -Unique) {
        if (-not (Test-Path -LiteralPath $r)) { continue }
        $dirs.Add($r)
        foreach ($c in Get-ChildItem -LiteralPath $r -Directory -Force -ErrorAction SilentlyContinue) {
            if ($skip -contains $c.Name) { continue }
            $dirs.Add($c.FullName)
            Get-ChildItem -LiteralPath $c.FullName -Directory -Force -ErrorAction SilentlyContinue | ForEach-Object { $dirs.Add($_.FullName) }
        }
    }
    $seen = @{}
    foreach ($d in @($dirs) + $late) {
        $r = Get-Runner $d
        if ($r -and -not $seen.ContainsKey($r.Mods.ToLower())) { $seen[$r.Mods.ToLower()] = 1; $r }
    }
}

function Test-Payload {
    if (-not $dll) { throw "the 'mods' folder is missing next to install.ps1: extract the whole zip first" }
    if (-not (Get-ChildItem -LiteralPath (Join-Path $payload $Name) -Filter *.ftp -File -ErrorAction SilentlyContinue)) {
        throw "mods\$Name is missing or empty: extract the whole zip first"
    }
}

function Remove-Mod($r) {
    $sub = Join-Path $r.Mods $Name
    foreach ($f in "$Name.dll", "$Name.log") {
        $p = Join-Path $r.Mods $f
        if (Test-Path -LiteralPath $p) { Remove-Item -LiteralPath $p -Force }
    }
    if (Test-Path -LiteralPath $sub) {
        Get-ChildItem -LiteralPath $sub -File | Where-Object { $_.Extension -in '.ftp', '.ftt' -and $_.BaseName -notlike '*.LOCAL' } |
            Remove-Item -Force
        if (-not (Get-ChildItem -LiteralPath $sub -Force)) { Remove-Item -LiteralPath $sub -Force }
    }
}

function Install-Mod($r) {
    $sub = Join-Path $r.Mods $Name
    New-Item -ItemType Directory -Force $sub | Out-Null
    try { Remove-Mod $r } catch { throw "cannot replace the old files in $($r.Mods): close the game and try again" }
    New-Item -ItemType Directory -Force $sub | Out-Null
    Copy-Item $dll.FullName $r.Mods -Force
    Get-ChildItem -LiteralPath (Join-Path $payload $Name) -File | Where-Object { $_.Extension -in '.ftp', '.ftt' } |
        Copy-Item -Destination $sub -Force
    $spy = Get-ChildItem -LiteralPath $r.Mods -Filter '*iospy*.dll' -File -ErrorAction SilentlyContinue
    if ($spy) { Write-Host "  warning: $($spy.Name -join ', ') hooks the same function; rename it to .off" -ForegroundColor Yellow }
}

function Read-Choice($found) {
    if ($found.Count -eq 1 -and $Yes) { return , $found }
    if ($found.Count -eq 0) {
        Write-Host 'No runner found. Paste the folder of your runner (the one with vodka.exe, larp.exe or the MiniXS launcher),'
        Write-Host 'or the mods folder of your runner if it is not one of these:'
        $r = Get-Runner ((Read-Host '>').Trim('"', ' '))
        if (-not $r) { throw 'no runner in that folder: paste the runner folder, or its mods folder' }
        return , @($r)
    }
    Write-Host 'Runners found:'
    for ($i = 0; $i -lt $found.Count; $i++) { Write-Host ('  {0}. {1,-26} {2}' -f ($i + 1), $found[$i].Name, $found[$i].Root) }
    Write-Host 'Runner not in the list? Paste its folder, or its mods folder.'
    $prompt = if ($found.Count -eq 1) { 'Press Enter to use it, or paste another folder' } else { 'Number(s) separated by commas, A for all, or a folder path' }
    $ans = (Read-Host $prompt).Trim('"', ' ')
    if ($ans -ieq 'a' -or (-not $ans -and $found.Count -eq 1)) { return , $found }
    if ($ans -match '^[\d,\s]+$') {
        return , @($ans -split '[,\s]+' | Where-Object { $_ } | ForEach-Object {
            $n = [int]$_; if ($n -lt 1 -or $n -gt $found.Count) { throw "no runner number $n" }; $found[$n - 1] })
    }
    $r = Get-Runner $ans
    if (-not $r) { throw 'no runner in that folder: paste the runner folder, or its mods folder' }
    return , @($r)
}

try {
    Write-Host "$Name $(if ($Uninstall) { 'uninstaller' } else { 'installer' })`n"
    if ($Path) {
        $r = Get-Runner $Path
        if (-not $r) { throw "no runner found in $Path (looked for vodka.exe, larp.exe, bin\larp.exe, the MiniXS launcher, or $appLarp; a mods folder is also accepted)" }
        $targets = @($r)
    } else {
        Write-Host 'Looking for runners...'
        $found = @(Find-Runners)
        if ($List) { $found | ForEach-Object { '{0,-26} {1}' -f $_.Name, $_.Mods }; exit 0 }
        if ($Uninstall) { $found = @($found | Where-Object { Test-Path -LiteralPath (Join-Path $_.Mods "$Name.dll") }) }
        $targets = if ($All) { $found } else { Read-Choice $found }
    }
    if (-not $targets) { throw 'nothing to do' }
    if (-not $Uninstall) { Test-Payload }
    foreach ($r in $targets) {
        if ($Uninstall) { Remove-Mod $r; Write-Host "removed from $($r.Name): $($r.Mods)" -ForegroundColor Green }
        else { Install-Mod $r; Write-Host "installed for $($r.Name): $($r.Mods)" -ForegroundColor Green }
    }
    if (-not $Uninstall) {
        if ($env:LARP_NO_MODS -eq '1') { Write-Host 'warning: LARP_NO_MODS=1 is set, the runner will not load mods' -ForegroundColor Yellow }
        Write-Host "`nStart the game as usual. If your launcher has a Mods page, check that $Name is enabled."
        Write-Host "The mod writes mods\$Name.log: it should say 'ready' when the cutscene loads."
    }
} catch {
    Write-Host "error: $($_.Exception.Message)" -ForegroundColor Red
    exit 1
}
