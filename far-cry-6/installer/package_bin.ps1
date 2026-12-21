# Builds the drag-and-drop package: release\FC6_RTGI_<version>_drag-into-bin.zip
# Its contents go straight into Far Cry 6's bin folder (where FarCry6.exe is):
#   dxgi.dll                        ReShade 6.8.0 with full add-on support
#   fc6_rtgi.addon64                the mod (release build: no research logging, no F2-trace hooks)
#   fc6_rtgi_ngx\nvngx_dlssd.dll    NVIDIA DLSS Ray Reconstruction
#   fc6_rtgi_ngx\nvngx_dlss.dll     NVIDIA DLSS (Super Resolution)
#   fc6_rtgi_ffx\                   AMD FSR (FidelityFX loader, upscaler, Ray Regeneration)
#   fc6_rtgi_docs\                  read-me, credits and licences
# No ReShade.ini: an existing one is left alone, and ReShade makes one on first start.
# Run build.bat first. Usage: powershell -ExecutionPolicy Bypass -File installer\package_bin.ps1 [-Version 0.2] [-Name claudetracing0.2]   (Name: the zip's name instead of the usual one)
param([string]$Version = (Get-Date -Format "yyyy.MM.dd"), [string]$Name = "FC6_RTGI_${Version}_drag-into-bin")
$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$Inst = Join-Path $Root "installer"
$Out = Join-Path $Root "release"                       # the zip
$Stage = Join-Path $Root "out\release\FC6_RTGI_bin"   # staging copy of its contents
New-Item -ItemType Directory -Force $Out | Out-Null

$files = [ordered]@{
    "dxgi.dll"                          = Join-Path $Root "third_party\reshade\dxgi.dll"
    "fc6_rtgi.addon64"                  = Join-Path $Root "out\release_fc6_rtgi.addon64"
    "fc6_rtgi_ngx\nvngx_dlssd.dll"      = Join-Path $Root "third_party\dlss\bin\nvngx_dlssd.dll"
    "fc6_rtgi_ngx\nvngx_dlss.dll"       = Join-Path $Root "third_party\dlss_sr\nvngx_dlss.dll"
    "fc6_rtgi_ffx\amd_fidelityfx_loader_dx12.dll"   = Join-Path $Root "third_party\ffx\bin\amd_fidelityfx_loader_dx12.dll"
    "fc6_rtgi_ffx\amd_fidelityfx_upscaler_dx12.dll" = Join-Path $Root "third_party\ffx\bin\amd_fidelityfx_upscaler_dx12.dll"
    "fc6_rtgi_ffx\amd_fidelityfx_denoiser_dx12.dll" = Join-Path $Root "third_party\ffx\bin\amd_fidelityfx_denoiser_dx12.dll"
    "fc6_rtgi_ffx\amd_fidelityfx_framegeneration_dx12.dll" = Join-Path $Root "third_party\ffx\bin\amd_fidelityfx_framegeneration_dx12.dll"
    "fc6_rtgi_sl\sl.interposer.dll" = Join-Path $Root "third_party\streamline\bin\sl.interposer.dll"
    "fc6_rtgi_sl\sl.common.dll" = Join-Path $Root "third_party\streamline\bin\sl.common.dll"
    "fc6_rtgi_sl\sl.dlss_g.dll" = Join-Path $Root "third_party\streamline\bin\sl.dlss_g.dll"
    "fc6_rtgi_sl\sl.reflex.dll" = Join-Path $Root "third_party\streamline\bin\sl.reflex.dll"
    "fc6_rtgi_sl\sl.pcl.dll" = Join-Path $Root "third_party\streamline\bin\sl.pcl.dll"
    "fc6_rtgi_sl\nvngx_dlssg.dll" = Join-Path $Root "third_party\streamline\bin\nvngx_dlssg.dll"
    "fc6_rtgi_docs\README.txt"          = Join-Path $Inst "README_drag-into-bin.txt"
    "fc6_rtgi_docs\THIRD-PARTY.txt"     = Join-Path $Inst "THIRD-PARTY.txt"
    "fc6_rtgi_docs\CREDITS.txt"         = Join-Path $Inst "CREDITS.txt"
    "fc6_rtgi_docs\LICENSE-NRD.txt"     = Join-Path $Root "third_party\nrd\LICENSE.txt"
    "fc6_rtgi_docs\LICENSE-FidelityFX.txt" = Join-Path $Root "third_party\ffx\license.md"
    "fc6_rtgi_docs\LICENSE-DLSS.txt"    = Join-Path $Root "third_party\dlss\LICENSE.txt"
    "fc6_rtgi_docs\LICENSE-Streamline.txt" = Join-Path $Root "third_party\streamline\license.txt"
    "fc6_rtgi_docs\LICENSE-Streamline-Reflex.txt" = Join-Path $Root "third_party\streamline\bin\reflex.license.txt"
    "fc6_rtgi_docs\LICENSE-Streamline-DLSS.txt" = Join-Path $Root "third_party\streamline\bin\nvngx_dlss.license.txt"
    "fc6_rtgi_docs\LICENSE-ReShade.txt" = Join-Path $Root "third_party\reshade\LICENSE.md"
    "fc6_rtgi_docs\LICENSE-MathLib.txt" = Join-Path $Inst "LICENSE-MathLib.txt"
    "fc6_rtgi_docs\LICENSE-ShaderMake.txt" = Join-Path $Inst "LICENSE-ShaderMake.txt"
    "fc6_rtgi_docs\LICENSE-ImGui.txt" = Join-Path $Inst "LICENSE-ImGui.txt"
}
foreach ($k in $files.Keys) { if (-not (Test-Path $files[$k])) { throw "Missing $($files[$k]) (run build.bat first?)" } }

# the ReShade DLL must be the add-on build, 6.8 or newer
$rv = (Get-Item $files["dxgi.dll"]).VersionInfo
if ($rv.ProductName -ne "ReShade" -or [version]($rv.FileVersion -replace ',', '.') -lt [version]"6.8.0.0") { throw "third_party\reshade\dxgi.dll is not ReShade 6.8+ ($($rv.ProductName) $($rv.FileVersion))" }

if (Test-Path $Stage) { Remove-Item $Stage -Recurse -Force }
foreach ($k in $files.Keys)
{
    $dst = Join-Path $Stage $k
    New-Item -ItemType Directory -Force (Split-Path $dst) | Out-Null
    Copy-Item $files[$k] $dst
}

$zip = Join-Path $Out "$Name.zip"
if (Test-Path $zip) { Remove-Item $zip -Force }
# .NET's writer (not Compress-Archive, which stores "folder\file" names some unzip tools mishandle)
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$za = [IO.Compression.ZipFile]::Open($zip, [IO.Compression.ZipArchiveMode]::Create)
try
{
    foreach ($k in $files.Keys)
    {
        $e = $za.CreateEntry(($k -replace '\\', '/'), [IO.Compression.CompressionLevel]::Optimal)
        $w = $e.Open(); $r = [IO.File]::OpenRead((Join-Path $Stage $k))
        try { $r.CopyTo($w) } finally { $r.Dispose(); $w.Dispose() }
    }
}
finally { $za.Dispose() }
"zip: $zip ({0:N1} MB)" -f ((Get-Item $zip).Length / 1MB)
