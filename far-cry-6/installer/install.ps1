# FC6 RTGI installer: ray-traced global illumination and DLSS Ray Reconstruction for Far Cry 6.
# Needs: an NVIDIA GeForce RTX GPU, Far Cry 6, and ReShade with full add-on support installed for FarCry6.exe.
#
#   install.ps1                     install (finds the game, asks before anything it changes)
#   install.ps1 -GameDir <folder>   use this Far Cry 6 folder (the one containing bin\FarCry6.exe)
#   install.ps1 -Uninstall          remove the mod (restores a replaced add-on file if one was backed up)
#   install.ps1 -CheckOnly          only run the checks, change nothing
#   install.ps1 -Quiet              no questions (defaults: install, keep existing settings)
#   install.ps1 -Force              install even if no NVIDIA RTX GPU is found
param(
    [string]$GameDir = "",
    [switch]$Uninstall,
    [switch]$CheckOnly,
    [switch]$Quiet,
    [switch]$Force,
    [switch]$Elevated
)
$ErrorActionPreference = "Stop"
$Here = Split-Path -Parent $MyInvocation.MyCommand.Path
$ModName = "FC6 RTGI"
$AddonFile = "fc6_rtgi.addon64"
$NgxFolder = "fc6_rtgi_ngx"
$NgxDll = "nvngx_dlssd.dll"
$FfxFolder = "fc6_rtgi_ffx"   # AMD FSR
$FfxDlls = @("amd_fidelityfx_loader_dx12.dll", "amd_fidelityfx_upscaler_dx12.dll", "amd_fidelityfx_denoiser_dx12.dll")
$Manifest = "fc6_rtgi_install.txt"
$MinDriver = [version]"560.0"

function Say([string]$t, [string]$c = "Gray") { Write-Host $t -ForegroundColor $c }
function Ok([string]$t) { Say "  [ok]   $t" "Green" }
function Warn([string]$t) { Say "  [warn] $t" "Yellow" }
function Bad([string]$t) { Say "  [fail] $t" "Red" }
function Ask([string]$q, [bool]$def = $true) {
    if ($Quiet) { return $def }
    $suffix = if ($def) { "[Y/n]" } else { "[y/N]" }
    $a = Read-Host "$q $suffix"
    if ([string]::IsNullOrWhiteSpace($a)) { return $def }
    return $a.Trim().ToLower().StartsWith("y")
}
function Finish([int]$code) {
    if (-not $Quiet) { Write-Host ""; Read-Host "Press Enter to close" | Out-Null }
    exit $code
}

Say ""
Say "=== $ModName installer ===" "Cyan"
Say "Ray-traced global illumination and DLSS Ray Reconstruction for Far Cry 6 (ReShade add-on)."
Say ""

# ---------------------------------------------------------------------------------------------------------
# 1. GPU and driver
# ---------------------------------------------------------------------------------------------------------
Say "Checking the graphics card..." "Cyan"
$gpus = @(Get-CimInstance Win32_VideoController -ErrorAction SilentlyContinue)
$nv = @($gpus | Where-Object { $_.Name -match "NVIDIA" })
$rtx = @($nv | Where-Object { $_.Name -match "RTX" })
if ($rtx.Count -gt 0) {
    $g = $rtx[0]
    # Windows driver version a.b.CC.DDDD -> NVIDIA version CDD.DD (last five digits)
    $digits = ($g.DriverVersion -replace "\.", "")
    $nvver = $null
    if ($digits.Length -ge 5) { $last = $digits.Substring($digits.Length - 5); $nvver = [version]("{0}.{1}" -f [int]$last.Substring(0, 3), $last.Substring(3, 2)) }
    Ok "$($g.Name)"
    if ($nvver) {
        if ($nvver -ge $MinDriver) { Ok "NVIDIA driver $nvver" }
        else { Warn "NVIDIA driver $nvver is old. Ray Reconstruction needs a recent driver (560 or newer recommended): update from nvidia.com or the NVIDIA app." }
    }
} elseif ($nv.Count -gt 0) {
    Bad "$($nv[0].Name): DLSS Ray Reconstruction and the mod's ray tracing need a GeForce RTX card (20 series or newer)."
    if (-not $Force) { Finish 1 }
    Warn "Continuing because of -Force."
} else {
    Bad "No NVIDIA GPU found ($((@($gpus | ForEach-Object { $_.Name }) -join ', '))). This mod needs a GeForce RTX card."
    if (-not $Force) { Finish 1 }
    Warn "Continuing because of -Force."
}

# ---------------------------------------------------------------------------------------------------------
# 2. Find Far Cry 6
# ---------------------------------------------------------------------------------------------------------
# [IO.Path]/[IO.File] instead of Join-Path/Test-Path: those throw for a drive that isn't connected (old Steam libraries)
function Test-Game([string]$d) { try { return $d -and [IO.File]::Exists([IO.Path]::Combine($d, "bin\FarCry6.exe")) } catch { return $false } }
function Find-Game {
    $cands = New-Object System.Collections.Generic.List[string]
    # Ubisoft Connect
    foreach ($k in @("HKLM:\SOFTWARE\WOW6432Node\Ubisoft\Launcher\Installs\*", "HKLM:\SOFTWARE\Ubisoft\Launcher\Installs\*")) {
        Get-ItemProperty $k -ErrorAction SilentlyContinue | ForEach-Object { if ($_.InstallDir) { $cands.Add(($_.InstallDir -replace "/", "\")) } }
    }
    $cands.Add("${env:ProgramFiles(x86)}\Ubisoft\Ubisoft Game Launcher\games\Far Cry 6")
    # Steam libraries
    $steam = (Get-ItemProperty "HKCU:\Software\Valve\Steam" -ErrorAction SilentlyContinue).SteamPath
    if ($steam) {
        $vdf = [IO.Path]::Combine(($steam -replace "/", "\"), "steamapps\libraryfolders.vdf")
        $libs = @(($steam -replace "/", "\"))
        if (Test-Path $vdf) { Select-String -Path $vdf -Pattern '"path"\s+"([^"]+)"' | ForEach-Object { $libs += ($_.Matches[0].Groups[1].Value -replace "\\\\", "\") } }
        foreach ($l in $libs) { $cands.Add([IO.Path]::Combine($l, "steamapps\common\Far Cry 6")) }
    }
    # Epic
    foreach ($e in @("$env:ProgramFiles\Epic Games\FarCry6", "$env:ProgramFiles\Epic Games\Far Cry 6")) { $cands.Add($e) }
    foreach ($c in $cands) { if (Test-Game $c) { return [IO.Path]::GetFullPath($c) } }
    return $null
}

Say ""
Say "Looking for Far Cry 6..." "Cyan"
if ($GameDir -and -not (Test-Game $GameDir)) { Bad "'$GameDir' doesn't contain bin\FarCry6.exe."; $GameDir = "" }
if ($GameDir) { $GameDir = [IO.Path]::GetFullPath($GameDir) }
if (-not $GameDir) { $GameDir = Find-Game }
if (-not $GameDir -and -not $Quiet) {
    Warn "Far Cry 6 wasn't found automatically. Pick the Far Cry 6 folder (the one that contains 'bin')."
    Add-Type -AssemblyName System.Windows.Forms
    $dlg = New-Object System.Windows.Forms.FolderBrowserDialog
    $dlg.Description = "Select the Far Cry 6 folder (it contains bin\FarCry6.exe)"
    if ($dlg.ShowDialog() -eq [System.Windows.Forms.DialogResult]::OK -and (Test-Game $dlg.SelectedPath)) { $GameDir = $dlg.SelectedPath }
}
if (-not $GameDir) { Bad "Far Cry 6 not found. Run again with -GameDir `"<your Far Cry 6 folder>`"."; Finish 1 }
$Bin = Join-Path $GameDir "bin"
Ok "Far Cry 6: $GameDir"

if (Get-Process FarCry6 -ErrorAction SilentlyContinue) { Bad "Far Cry 6 is running. Close the game, then run this again."; Finish 1 }

# ---------------------------------------------------------------------------------------------------------
# 3. ReShade with add-on support
# ---------------------------------------------------------------------------------------------------------
Say ""
Say "Checking ReShade..." "Cyan"
$rs = $null
foreach ($n in @("dxgi.dll", "d3d12.dll", "ReShade64.dll")) {
    $p = Join-Path $Bin $n
    if (Test-Path $p) { $vi = (Get-Item $p).VersionInfo; if ($vi.ProductName -eq "ReShade") { $rs = @{ File = $n; Version = $vi.ProductVersion } } }
}
if ($rs) {
    $v = [version](($rs.Version -split "[^0-9.]")[0])
    if ($v -ge [version]"6.0") { Ok "ReShade $($rs.Version) ($($rs.File))" }
    else { Warn "ReShade $($rs.Version) is old: install ReShade 6.x with full add-on support." }
    Say "         The mod needs the ReShade build *with full add-on support* (reshade.me, 'with full add-on support' download)." "DarkGray"
    Say "         If the game shows no 'FC6 RTGI' window in the ReShade overlay, that build is missing." "DarkGray"
} else {
    Bad "ReShade isn't installed for Far Cry 6."
    Say "  Install ReShade *with full add-on support* from https://reshade.me :" "Gray"
    Say "    pick bin\FarCry6.exe, choose DirectX 10/11/12, effects are optional. Then run this installer again." "Gray"
    if (-not $CheckOnly -and (Ask "Open reshade.me in your browser now?" $true)) { Start-Process "https://reshade.me" }
    Finish 1
}

# ---------------------------------------------------------------------------------------------------------
# 4. Admin rights if the game folder needs them
# ---------------------------------------------------------------------------------------------------------
function Test-Writable([string]$d) {
    try { $t = Join-Path $d ("fc6_rtgi_write_test_" + [guid]::NewGuid().ToString("N")); [IO.File]::WriteAllText($t, "x"); Remove-Item $t -Force; return $true } catch { return $false }
}
if ($CheckOnly) {
    Say ""
    if (Test-Writable $Bin) { Ok "Game folder is writable." } else { Warn "Installing into this folder needs administrator rights (the installer will ask)." }
    $installed = Test-Path (Join-Path $Bin $AddonFile)
    Say ""
    Say ("Checks done. The mod is {0}installed here." -f $(if ($installed) { "" } else { "not " })) "Cyan"
    Finish 0
}
if (-not (Test-Writable $Bin)) {
    if ($Elevated) { Bad "Can't write to $Bin even as administrator."; Finish 1 }
    Say ""
    Say "The game folder needs administrator rights; Windows will ask for permission." "Yellow"
    $args2 = @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", "`"$($MyInvocation.MyCommand.Path)`"", "-GameDir", "`"$GameDir`"", "-Elevated")
    if ($Uninstall) { $args2 += "-Uninstall" }
    if ($Quiet) { $args2 += "-Quiet" }
    if ($Force) { $args2 += "-Force" }
    try { $p = Start-Process powershell -Verb RunAs -ArgumentList $args2 -Wait -PassThru; exit $p.ExitCode }
    catch { Bad "Administrator rights were declined. Nothing was changed."; Finish 1 }
}

$IniPath = Join-Path $Bin "ReShade.ini"
function Remove-IniSection([string]$path, [string]$section) {
    if (-not (Test-Path $path)) { return }
    $out = New-Object System.Collections.Generic.List[string]; $skip = $false
    foreach ($line in [IO.File]::ReadAllLines($path)) {
        if ($line -match '^\s*\[(.+)\]\s*$') { $skip = ($Matches[1] -eq $section) }
        if (-not $skip) { $out.Add($line) }
    }
    while ($out.Count -gt 0 -and [string]::IsNullOrWhiteSpace($out[$out.Count - 1])) { $out.RemoveAt($out.Count - 1) }
    [IO.File]::WriteAllLines($path, $out)
}

# ---------------------------------------------------------------------------------------------------------
# 5a. Uninstall
# ---------------------------------------------------------------------------------------------------------
if ($Uninstall) {
    Say ""
    Say "Removing $ModName from $Bin ..." "Cyan"
    $addon = Join-Path $Bin $AddonFile
    if (Test-Path $addon) { Remove-Item $addon -Force; Ok "Removed $AddonFile" }
    if (Test-Path "$addon.bak") { Move-Item "$addon.bak" $addon -Force; Ok "Restored the $AddonFile that was there before" }
    $ngx = Join-Path $Bin $NgxFolder
    if (Test-Path $ngx) { Remove-Item $ngx -Recurse -Force; Ok "Removed $NgxFolder\" }
    $ffx = Join-Path $Bin $FfxFolder
    if (Test-Path $ffx) { Remove-Item $ffx -Recurse -Force; Ok "Removed $FfxFolder\" }
    foreach ($f in @($Manifest, "fc6_rtgi_uninstall.bat")) { $p = Join-Path $Bin $f; if (Test-Path $p) { Remove-Item $p -Force } }
    if ((Test-Path $IniPath) -and (Ask "Also remove the mod's saved settings from ReShade.ini?" $true)) { Remove-IniSection $IniPath "FC6_RTGI"; Ok "Settings removed" }
    Say ""
    Say "$ModName is uninstalled. ReShade itself is left as it was." "Green"
    Finish 0
}

# ---------------------------------------------------------------------------------------------------------
# 5b. Install
# ---------------------------------------------------------------------------------------------------------
foreach ($f in @($AddonFile, $NgxDll, "install.ps1")) {
    if (-not (Test-Path (Join-Path $Here $f))) { Bad "Installer file missing: $f (unpack the whole package first)."; Finish 1 }
}
Say ""
Say "Ready to install into $Bin :" "Cyan"
Say "  $AddonFile                 the mod (a ReShade add-on)"
Say "  $NgxFolder\$NgxDll   NVIDIA DLSS Ray Reconstruction runtime"
Say "  fc6_rtgi_uninstall.bat         to remove it later"
if (-not (Ask "Install?" $true)) { Say "Nothing was changed."; Finish 0 }

$addon = Join-Path $Bin $AddonFile
if ((Test-Path $addon) -and -not (Test-Path (Join-Path $Bin $Manifest)) -and -not (Test-Path "$addon.bak")) {
    Copy-Item $addon "$addon.bak" -Force; Warn "An $AddonFile from elsewhere was there: backed up as $AddonFile.bak"
}
Copy-Item (Join-Path $Here $AddonFile) $addon -Force
New-Item -ItemType Directory -Force (Join-Path $Bin $NgxFolder) | Out-Null
Copy-Item (Join-Path $Here $NgxDll) (Join-Path $Bin "$NgxFolder\$NgxDll") -Force
# optional upscalers: DLSS Super Resolution and AMD FSR
$sr = Join-Path $Here "nvngx_dlss.dll"; if (Test-Path $sr) { Copy-Item $sr (Join-Path $Bin "$NgxFolder\nvngx_dlss.dll") -Force }
foreach ($f in $FfxDlls) { $p = Join-Path $Here $f; if (Test-Path $p) { New-Item -ItemType Directory -Force (Join-Path $Bin $FfxFolder) | Out-Null; Copy-Item $p (Join-Path $Bin "$FfxFolder\$f") -Force } }
Copy-Item (Join-Path $Here "install.ps1") (Join-Path $Bin "$NgxFolder\install.ps1") -Force
foreach ($lic in @("LICENSE-DLSS.txt", "LICENSE-NRD.txt", "LICENSE-FidelityFX.txt", "CREDITS.txt", "THIRD-PARTY.txt", "README.txt")) { $p = Join-Path $Here $lic; if (Test-Path $p) { Copy-Item $p (Join-Path $Bin "$NgxFolder\$lic") -Force } }
# "(goto)" ends the batch file before PowerShell deletes it (the rest of the line is already parsed), so cmd doesn't complain
$un = "@echo off`r`n(goto) 2>nul & powershell -NoProfile -ExecutionPolicy Bypass -File `"%~dp0$NgxFolder\install.ps1`" -Uninstall -GameDir `"%~dp0..`"`r`n"
[IO.File]::WriteAllText((Join-Path $Bin "fc6_rtgi_uninstall.bat"), $un)
[IO.File]::WriteAllLines((Join-Path $Bin $Manifest), @("FC6 RTGI installed $(Get-Date -Format s)", $AddonFile, "$NgxFolder\", "fc6_rtgi_uninstall.bat"))
Ok "Files copied"

# Starting settings (the in-game window changes them later)
$hasSettings = (Test-Path $IniPath) -and ((Get-Content $IniPath -ErrorAction SilentlyContinue) -match '^\s*\[FC6_RTGI\]\s*$')
$enable = if ($hasSettings) { Ask "Reset the mod's settings to: Ray Reconstruction on, GI on?" $false } else { Ask "Start with Ray Reconstruction and GI switched on?" $true }
if ($enable) {
    Remove-IniSection $IniPath "FC6_RTGI"
    $sec = @("", "[FC6_RTGI]", "AntiAliasing=4", "Reflections=3", "GI=1", "GIStrength=0.75", "GIRayLength=300", "GISpatialRadius=24", "GIHistory=20", "GICacheCell=0.0625", "RRJitterFlip=0", "RRMatrices=0")
    [IO.File]::AppendAllLines($IniPath, [string[]]$sec)
    Ok "Ray Reconstruction and GI will be on when the game starts"
}

Say ""
Say "Installed." "Green"
Say "In the game:" "Cyan"
Say "  1. Graphics settings: turn DXR reflections on (the mod traces against the game's ray tracing scene)."
Say "  2. Open the ReShade overlay (Home key by default): the 'FC6 RTGI' window has every setting."
Say "  3. Hotkeys: F3 anti-aliasing (FC6 TAA / Ray Reconstruction), F4 reflections, F10 GI."
Say "To remove it: run fc6_rtgi_uninstall.bat in the game's bin folder."
Finish 0
