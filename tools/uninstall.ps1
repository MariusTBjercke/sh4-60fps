<#
.SYNOPSIS
  Remove sh4-60fps from a game folder and restore the module stack it replaced.

.DESCRIPTION
  Reads sh4_60fps.install.json, puts d3d8_upstream.dll back as d3d8.dll,
  removes only the files the install script owns, and compares the resulting
  module-stack hashes with the snapshot the installer recorded. A drift is
  reported and the script exits non-zero.

  It refuses to run while the game is open and (without -Force) when d3d8.dll
  is not the build the manifest says was installed.

.PARAMETER Game
  Game folder. Defaults to [game].dir in config.local.toml.

.PARAMETER Force
  Continue when d3d8.dll is not the recorded build.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File tools\uninstall.ps1
#>
[CmdletBinding()]
param(
    [string]$Game,
    [switch]$Force
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'install-common.ps1')

$root = Split-Path -Parent $PSScriptRoot
$manifestName = 'sh4_60fps.install.json'
$iniName = 'sh4_60fps.ini'
$logName = 'sh4_60fps.log'
$stagingName = 'd3d8.new.dll'
$excludedRelative = @($manifestName, $iniName, $logName, $stagingName, 'plugin_probe.log')

$gameDir = Resolve-GameDir -Root $root -Game $Game
$exePath = Join-Path $gameDir 'SILENT HILL 4.exe'
if (-not (Test-Path -LiteralPath $exePath)) {
    throw "not the Silent Hill 4 folder (no SILENT HILL 4.exe): $gameDir"
}
Assert-GameClosed $exePath

$manifestPath = Join-Path $gameDir $manifestName
if (-not (Test-Path -LiteralPath $manifestPath)) {
    throw "no $manifestName in $gameDir; there is nothing to uninstall"
}
$manifest = Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json

$target = Join-Path $gameDir 'd3d8.dll'
$current = Get-Sha256 $target
if ($current -ne $manifest.installed_sha256) {
    if (-not $Force) {
        throw "d3d8.dll is $current, not the installed build $($manifest.installed_sha256); refusing without -Force"
    }
    Write-Warning "removing a d3d8.dll that is not the build recorded in the manifest"
}

$upstreamName = if ($manifest.previous -and $manifest.previous.renamed_to) {
    $manifest.previous.renamed_to
} else {
    'd3d8_upstream.dll'
}
$upstream = Join-Path $gameDir $upstreamName
$previousHash = if ($manifest.previous) { $manifest.previous.sha256 } else { $null }

Save-ManifestCopy -Root $root -ManifestPath $manifestPath -Reason 'uninstall'

if ($previousHash) {
    if (-not (Test-Path -LiteralPath $upstream)) {
        if (-not $Force) {
            throw "$upstreamName is missing; cannot restore the original d3d8.dll. Restore it by hand or rerun with -Force to remove only our files"
        }
        Write-Warning "$upstreamName is missing; removing our d3d8.dll without restoring the original"
        Remove-Item -LiteralPath $target -Force
    } else {
        Remove-Item -LiteralPath $target -Force
        Rename-Item -LiteralPath $upstream -NewName 'd3d8.dll'
        $restored = Get-Sha256 $target
        if ($restored -ne $previousHash) {
            throw "restored d3d8.dll hash $restored does not match the recorded $previousHash"
        }
        Write-Output "uninstall: d3d8.dll restored from $upstreamName (sha256 $restored)"
    }
} else {
    Remove-Item -LiteralPath $target -Force
    Write-Output 'uninstall: removed our d3d8.dll (the manifest recorded no previous module)'
}

if ($manifest.ini_created -and (Test-Path -LiteralPath (Join-Path $gameDir $iniName))) {
    Remove-Item -LiteralPath (Join-Path $gameDir $iniName) -Force
}
if (Test-Path -LiteralPath (Join-Path $gameDir $logName)) {
    Remove-Item -LiteralPath (Join-Path $gameDir $logName) -Force
}
if (Test-Path -LiteralPath (Join-Path $gameDir $stagingName)) {
    Remove-Item -LiteralPath (Join-Path $gameDir $stagingName) -Force
}
Remove-Item -LiteralPath $manifestPath -Force

$exeNow = Get-Sha256 $exePath
if ($manifest.exe_sha256 -and $exeNow -ne $manifest.exe_sha256) {
    Write-Warning "the exe sha256 is $exeNow, not the recorded $($manifest.exe_sha256)"
}

$snapshot = Get-StackSnapshot -GameDir $gameDir -Excluded $excludedRelative
$problems = @()
foreach ($relative in $manifest.snapshot.PSObject.Properties.Name) {
    $expected = $manifest.snapshot.$relative
    if (-not $snapshot.Contains($relative)) {
        $problems += "missing $relative"
    } elseif ($snapshot[$relative] -ne $expected) {
        $problems += "changed $relative ($($snapshot[$relative]) != $expected)"
    }
}
$additions = @()
foreach ($relative in $snapshot.Keys) {
    if (-not $manifest.snapshot.PSObject.Properties[$relative]) {
        $additions += $relative
    }
}

if ($additions.Count -gt 0) {
    Write-Output "uninstall: new files since install (not owned by this script): $($additions -join ', ')"
}
if ($problems.Count -gt 0) {
    Write-Warning "uninstall: the folder does not match the pre-install snapshot:`n  $($problems -join "`n  ")"
    exit 1
}

Write-Output "uninstall: module stack matches the pre-install snapshot ($($manifest.snapshot.PSObject.Properties.Name.Count) files)"
Write-Output 'uninstall: done'
