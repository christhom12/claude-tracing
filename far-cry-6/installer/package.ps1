# Builds the release package from the current build:
#   out\release\FC6_RTGI_<version>.zip        unpack, then Install.bat
#   out\release\FC6_RTGI_Setup_<version>.exe  self-extracting installer (installer\setup.cs), runs Install.bat
# Run build.bat first. Usage: powershell -ExecutionPolicy Bypass -File installer\package.ps1 [-Version 0.1]
param([string]$Version = (Get-Date -Format "yyyy.MM.dd"))
$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$Inst = Join-Path $Root "installer"
$Out = Join-Path $Root "out\release"
$Stage = Join-Path $Out "FC6_RTGI"

$files = [ordered]@{
    "fc6_rtgi.addon64"  = Join-Path $Root "out\release_fc6_rtgi.addon64"   # release build: no research/trace hooks
    "nvngx_dlssd.dll"   = Join-Path $Root "third_party\dlss\bin\nvngx_dlssd.dll"
    "nvngx_dlss.dll"    = Join-Path $Root "third_party\dlss_sr\nvngx_dlss.dll"
    "amd_fidelityfx_loader_dx12.dll"   = Join-Path $Root "third_party\ffx\bin\amd_fidelityfx_loader_dx12.dll"
    "amd_fidelityfx_upscaler_dx12.dll" = Join-Path $Root "third_party\ffx\bin\amd_fidelityfx_upscaler_dx12.dll"
    "amd_fidelityfx_denoiser_dx12.dll" = Join-Path $Root "third_party\ffx\bin\amd_fidelityfx_denoiser_dx12.dll"
    "CREDITS.txt"       = Join-Path $Inst "CREDITS.txt"
    "LICENSE-NRD.txt"   = Join-Path $Root "third_party\nrd\LICENSE.txt"
    "LICENSE-FidelityFX.txt" = Join-Path $Root "third_party\ffx\license.md"
    "LICENSE-DLSS.txt"  = Join-Path $Root "third_party\dlss\LICENSE.txt"
    "install.ps1"       = Join-Path $Inst "install.ps1"
    "Install.bat"       = Join-Path $Inst "Install.bat"
    "Uninstall.bat"     = Join-Path $Inst "Uninstall.bat"
    "README.txt"        = Join-Path $Inst "README.txt"
    "THIRD-PARTY.txt"   = Join-Path $Inst "THIRD-PARTY.txt"
}
foreach ($k in $files.Keys) { if (-not (Test-Path $files[$k])) { throw "Missing $($files[$k]) (run build.bat first?)" } }

if (Test-Path $Stage) { Remove-Item $Stage -Recurse -Force }
New-Item -ItemType Directory -Force $Stage | Out-Null
foreach ($k in $files.Keys) { Copy-Item $files[$k] (Join-Path $Stage $k) }

# zip
$zip = Join-Path $Out "FC6_RTGI_$Version.zip"
if (Test-Path $zip) { Remove-Item $zip -Force }
Compress-Archive -Path (Join-Path $Stage "*") -DestinationPath $zip -CompressionLevel Optimal
"zip: $zip ({0:N1} MB)" -f ((Get-Item $zip).Length / 1MB)

# setup exe: installer\setup.cs with the zip embedded, compiled by the C# compiler that ships with Windows
$exe = Join-Path $Out "FC6_RTGI_Setup_$Version.exe"
$csc = Join-Path $env:SystemRoot "Microsoft.NET\Framework64\v4.0.30319\csc.exe"
if (-not (Test-Path $csc)) { throw "C# compiler not found: $csc" }
$fw = Split-Path $csc
if (Test-Path $exe) { Remove-Item $exe -Force }
& $csc /nologo /target:exe /platform:anycpu /optimize+ "/out:$exe" "/resource:$zip,package.zip" `
    "/reference:$fw\System.IO.Compression.dll" "/reference:$fw\System.IO.Compression.FileSystem.dll" (Join-Path $Inst "setup.cs")
if ($LASTEXITCODE -ne 0 -or -not (Test-Path $exe)) { throw "Compiling setup.cs failed" }
"exe: $exe ({0:N1} MB)" -f ((Get-Item $exe).Length / 1MB)
