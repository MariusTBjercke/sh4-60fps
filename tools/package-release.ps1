<#
.SYNOPSIS
  Build dist\sh4-60fps-<version>.zip, laid out to extract straight into the game folder.

.DESCRIPTION
  The version comes from the first "## [x.y.z]" heading in CHANGELOG.md and must match
  SH4_VERSION in src\sh4.h. Runs build.bat first unless -NoBuild. The DLL ships as
  sh4_60fps.dll; sh4_60fps_install.bat copies it to d3d8.dll and keeps the previous
  d3d8.dll as d3d8_upstream.dll. Zip entries use "/" separators.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File tools\package-release.ps1
#>
param([string]$Version = '', [switch]$NoBuild)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

if (-not $Version) {
    $heading = Select-String -LiteralPath (Join-Path $root 'CHANGELOG.md') -Pattern '^## \[(\d+\.\d+\.\d+)\]' |
        Select-Object -First 1
    if (-not $heading) { throw 'no "## [x.y.z]" heading in CHANGELOG.md' }
    $Version = $heading.Matches[0].Groups[1].Value
}
$header = Get-Content -LiteralPath (Join-Path $root 'src\sh4.h') -Raw
if ($header -notmatch "#define SH4_VERSION `"$([regex]::Escape($Version))`"") {
    throw "src\sh4.h SH4_VERSION does not match $Version from CHANGELOG.md"
}
if (-not $NoBuild) {
    & cmd.exe /c (Join-Path $root 'build.bat')
    if ($LASTEXITCODE -ne 0) { throw 'build.bat failed' }
}
$dll = Join-Path $root 'build\sh4_60fps.dll'
$fileVersion = (Get-Item -LiteralPath $dll).VersionInfo.FileVersion
if ($fileVersion -ne "$Version.0") {
    throw "build\sh4_60fps.dll is version $fileVersion, expected $Version.0"
}

# Published path in the zip -> source path in the repository.
$sources = [ordered]@{
    'sh4_60fps.dll'           = 'build\sh4_60fps.dll'
    'sh4_60fps.ini'           = 'dist-files\sh4_60fps.ini'
    'sh4_60fps_install.bat'   = 'dist-files\sh4_60fps_install.bat'
    'sh4_60fps_uninstall.bat' = 'dist-files\sh4_60fps_uninstall.bat'
    'sh4_60fps_README.txt'    = 'docs\README.txt'
    'sh4_60fps_LICENSE.txt'   = 'LICENSE'
}
New-Item -ItemType Directory -Force -Path (Join-Path $root 'dist') | Out-Null
$zipPath = Join-Path $root "dist\sh4-60fps-$Version.zip"
if (Test-Path -LiteralPath $zipPath) { Remove-Item -LiteralPath $zipPath }

Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$zip = [System.IO.Compression.ZipFile]::Open($zipPath, [System.IO.Compression.ZipArchiveMode]::Create)
try {
    foreach ($entry in $sources.GetEnumerator()) {
        [void][System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
            $zip, (Join-Path $root $entry.Value), $entry.Key)
    }
}
finally { $zip.Dispose() }

$dllHash = (Get-FileHash -LiteralPath $dll -Algorithm SHA256).Hash.ToLowerInvariant()
$zipHash = (Get-FileHash -LiteralPath $zipPath -Algorithm SHA256).Hash.ToLowerInvariant()
Write-Output "Built $zipPath ($((Get-Item -LiteralPath $zipPath).Length) bytes)"
Write-Output "  zip sha256 $zipHash"
Write-Output "  sh4_60fps.dll $fileVersion sha256 $dllHash"
