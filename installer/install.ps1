# Mod installer: copies mods\<name>.dll and mods\<name>\*.ftp, *.ftt into the mods folder of a game runner.
# The name comes from the DLL shipped next to this script. No runner is known by name: the player picks the
# runner's folder or its mods folder in a Windows folder dialog, and the installer remembers it for updates.
#   install.cmd                    update the folders used before, or pick one
#   install.cmd -Path "<folder>"   use this runner folder or mods folder
#   install.cmd -New               pick another folder even if some are remembered
#   install.cmd -List              show the remembered folders
#   uninstall.cmd                  remove the mod from the remembered folders (or a picked one)
param([string]$Path = '', [switch]$New, [switch]$Uninstall, [switch]$Yes, [switch]$List)
$ErrorActionPreference = 'Stop'
$payload = Join-Path $PSScriptRoot 'mods'
$dll = Get-ChildItem -LiteralPath $payload -Filter *.dll -File -ErrorAction SilentlyContinue | Select-Object -First 1
$Name = if ($dll) { $dll.BaseName } else { '' }
$memory = Join-Path $env:LOCALAPPDATA "$Name\installs.txt"

function Get-Remembered {
    if (-not (Test-Path -LiteralPath $memory)) { return @() }
    @(Get-Content -LiteralPath $memory | Where-Object { $_ -and (Test-Path -LiteralPath $_ -PathType Container) } | Select-Object -Unique)
}

function Save-Remembered([string[]]$dirs) {
    New-Item -ItemType Directory -Force (Split-Path -Parent $memory) | Out-Null
    Set-Content -LiteralPath $memory -Value @($dirs | Select-Object -Unique) -Encoding UTF8
}

function Select-Folder([string]$title) {
    try {
        Add-Type -ErrorAction Stop -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class FolderDialog {
    [ComImport, Guid("DC1C5A9C-E88A-4dde-A5A1-60F82A20AEF7")] class FileOpenDialog { }
    [ComImport, Guid("42f85136-db7e-439c-85f1-e4075d135fc8"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IFileDialog {
        [PreserveSig] int Show(IntPtr parent);
        void SetFileTypes(uint n, IntPtr specs);
        void SetFileTypeIndex(uint i);
        void GetFileTypeIndex(out uint i);
        void Advise(IntPtr sink, out uint cookie);
        void Unadvise(uint cookie);
        void SetOptions(uint fos);
        void GetOptions(out uint fos);
        void SetDefaultFolder(IShellItem si);
        void SetFolder(IShellItem si);
        void GetFolder(out IShellItem si);
        void GetCurrentSelection(out IShellItem si);
        void SetFileName([MarshalAs(UnmanagedType.LPWStr)] string name);
        void GetFileName([MarshalAs(UnmanagedType.LPWStr)] out string name);
        void SetTitle([MarshalAs(UnmanagedType.LPWStr)] string title);
        void SetOkButtonLabel([MarshalAs(UnmanagedType.LPWStr)] string label);
        void SetFileNameLabel([MarshalAs(UnmanagedType.LPWStr)] string label);
        void GetResult(out IShellItem si);
    }
    [ComImport, Guid("43826D1E-E718-42EE-BC55-A1E261C37BFE"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IShellItem {
        void BindToHandler(IntPtr bc, ref Guid bhid, ref Guid riid, out IntPtr ppv);
        void GetParent(out IShellItem si);
        [PreserveSig] int GetDisplayName(uint sigdn, out IntPtr name);
    }
    [DllImport("kernel32.dll")] static extern IntPtr GetConsoleWindow();

    public static string Pick(string title) {
        IFileDialog d = (IFileDialog)new FileOpenDialog();
        try {
            d.SetOptions(0x20 | 0x40 | 0x800 | 0x8);   // pick folders, file system only, path must exist, keep cwd
            d.SetTitle(title);
            if (d.Show(GetConsoleWindow()) != 0) return null;
            IShellItem si; d.GetResult(out si);
            IntPtr p;
            if (si.GetDisplayName(0x80058000, out p) != 0) return null;   // SIGDN_FILESYSPATH
            try { return Marshal.PtrToStringUni(p); } finally { Marshal.FreeCoTaskMem(p); }
        } finally { Marshal.ReleaseComObject(d); }
    }
}
'@
        return [FolderDialog]::Pick($title)
    } catch {
        Write-Host "The folder window could not open ($($_.Exception.Message)). Paste the folder instead:"
        return (Read-Host '>').Trim('"', ' ')
    }
}

# The mods folder for a folder the player picked: the folder itself if it is a mods folder, its mods
# subfolder, or a new mods folder next to the runner's executable.
function Resolve-Mods([string]$dir) {
    if (-not $dir -or -not (Test-Path -LiteralPath $dir -PathType Container)) { throw "folder not found: $dir" }
    $dir = (Resolve-Path -LiteralPath $dir).Path.TrimEnd('\')
    $leaf = Split-Path -Leaf $dir
    if ($leaf -ieq $Name -and (Split-Path -Leaf (Split-Path -Parent $dir)) -ieq 'mods') { return Split-Path -Parent $dir }
    if ($leaf -ieq 'mods') { return $dir }
    $sub = Join-Path $dir 'mods'
    if (Test-Path -LiteralPath $sub -PathType Container) { return $sub }
    if (-not (Get-ChildItem -LiteralPath $dir -Filter *.exe -File -ErrorAction SilentlyContinue)) {
        throw "$dir has no mods folder and no .exe: pick the runner's folder (where its .exe is) or its mods folder"
    }
    if (-not $Yes) {
        $a = Read-Host "No mods folder in $dir. Create $sub? [Y/n]"
        if ($a -and $a -notmatch '^[yYoO]') { throw 'nothing done' }
    }
    New-Item -ItemType Directory -Force $sub | Out-Null
    return $sub
}

function Test-Payload {
    if (-not $dll) { throw "the 'mods' folder is missing next to install.ps1: extract the whole zip first" }
    if (-not (Get-ChildItem -LiteralPath (Join-Path $payload $Name) -Filter *.ftp -File -ErrorAction SilentlyContinue)) {
        throw "mods\$Name is missing or empty: extract the whole zip first"
    }
}

function Remove-Mod([string]$mods) {
    $sub = Join-Path $mods $Name
    foreach ($f in "$Name.dll", "$Name.log") {
        $p = Join-Path $mods $f
        if (Test-Path -LiteralPath $p) { Remove-Item -LiteralPath $p -Force }
    }
    if (Test-Path -LiteralPath $sub) {
        Get-ChildItem -LiteralPath $sub -File | Where-Object { $_.Extension -in '.ftp', '.ftt' -and $_.BaseName -notlike '*.LOCAL' } |
            Remove-Item -Force
        if (-not (Get-ChildItem -LiteralPath $sub -Force)) { Remove-Item -LiteralPath $sub -Force }
    }
}

function Install-Mod([string]$mods) {
    $sub = Join-Path $mods $Name
    try { Remove-Mod $mods } catch { throw "cannot replace the old files in ${mods}: close the game and try again" }
    New-Item -ItemType Directory -Force $sub | Out-Null
    Copy-Item $dll.FullName $mods -Force
    Get-ChildItem -LiteralPath (Join-Path $payload $Name) -File | Where-Object { $_.Extension -in '.ftp', '.ftt' } |
        Copy-Item -Destination $sub -Force
    $spy = Get-ChildItem -LiteralPath $mods -Filter '*iospy*.dll' -File -ErrorAction SilentlyContinue
    if ($spy) { Write-Host "  warning: $($spy.Name -join ', ') hooks the same function; rename it to .off" -ForegroundColor Yellow }
}

function Select-Targets {
    if ($Path) { return , @(Resolve-Mods $Path.Trim('"', ' ')) }
    $known = @(Get-Remembered | Where-Object { Test-Path -LiteralPath (Join-Path $_ "$Name.dll") })
    if ($known -and -not $New) {
        $what = if ($Uninstall) { 'remove it from' } else { 'update it in' }
        Write-Host "$Name is installed in:"
        $known | ForEach-Object { Write-Host "  $_" }
        if ($Yes) { return , $known }
        $a = Read-Host "Press Enter to $what these folders, or type N to choose another runner"
        if ($a -notmatch '^[nN]') { return , $known }
    }
    $title = if ($Uninstall) { "Choose the runner's mods folder to remove $Name from" } else { "Choose your runner's folder or its mods folder" }
    Write-Host 'Choose the folder in the window that opens (it may be behind this one).'
    $picked = Select-Folder $title
    if (-not $picked) { throw 'no folder chosen' }
    return , @(Resolve-Mods $picked)
}

try {
    if (-not $Name) { throw "the 'mods' folder is missing next to install.ps1: extract the whole zip first" }
    Write-Host "$Name $(if ($Uninstall) { 'uninstaller' } else { 'installer' })`n"
    if ($List) { Get-Remembered; exit 0 }
    if (-not $Uninstall) { Test-Payload }
    $targets = Select-Targets
    $kept = @(Get-Remembered)
    foreach ($m in $targets) {
        if ($Uninstall) {
            Remove-Mod $m
            $kept = @($kept | Where-Object { $_ -ine $m })
            Write-Host "removed from $m" -ForegroundColor Green
        } else {
            Install-Mod $m
            $kept += $m
            Write-Host "installed in $m" -ForegroundColor Green
        }
    }
    Save-Remembered $kept
    if (-not $Uninstall) {
        if ($env:LARP_NO_MODS -eq '1') { Write-Host 'warning: LARP_NO_MODS=1 is set, the runner will not load mods' -ForegroundColor Yellow }
        Write-Host "`nStart the game as usual. If your launcher has a Mods page, check that $Name is enabled."
        Write-Host "The mod writes mods\$Name.log: it should say 'ready' when the cutscene loads."
    }
} catch {
    Write-Host "error: $($_.Exception.Message)" -ForegroundColor Red
    exit 1
}
