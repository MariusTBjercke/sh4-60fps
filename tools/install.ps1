<#
.SYNOPSIS
  Install sh4-60fps as the d3d8 proxy in a Silent Hill 4 folder.

.DESCRIPTION
  Follows the scenario table in docs/re/INSTALLED-STACK.md:

    * SH4Framework owns d3d8.dll  -> rename it to d3d8_upstream.dll, install ours
    * GOG's wrapper owns d3d8.dll -> rename it to d3d8_upstream.dll, install ours
    * ours is already installed   -> upgrade in place from the manifest
    * anything else               -> refuse, list the hash; -Force backs it up first

  The script owns exactly these names in the game folder: d3d8.dll,
  d3d8_upstream.dll, sh4_60fps.ini, sh4_60fps.log and sh4_60fps.install.json.
  It never writes the exe, the saves, dxcfg.ini or goginput.ini, and it refuses
  to run while the game is open.

  The manifest records the module-stack hashes from before the installation so
  tools\uninstall.ps1 can restore the folder and prove it matches.

.PARAMETER Game
  Game folder. Defaults to [game].dir in config.local.toml.

.PARAMETER Dll
  Built proxy. Defaults to build\sh4_60fps.dll.

.PARAMETER Force
  Install over an unknown d3d8.dll after copying it to local\.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File tools\install.ps1
#>
[CmdletBinding()]
param(
    [string]$Game,
    [string]$Dll,
    [switch]$Force
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'install-common.ps1')

$root = Split-Path -Parent $PSScriptRoot
$manifestName = 'sh4_60fps.install.json'
$upstreamName = 'd3d8_upstream.dll'
$stagingName = 'd3d8.new.dll'
$iniName = 'sh4_60fps.ini'
$logName = 'sh4_60fps.log'
$excludedRelative = @($upstreamName, $stagingName, $manifestName, $iniName, $logName, 'plugin_probe.log')

# Hashes observed on the owner's install (2026-11-25, docs/re/INSTALLED-STACK.md).
# A different build of either wrapper is "unknown" and needs -Force.
$frameworkHash = '2fe5570b2089b3d47089e26a8196c2fcdea05b1d2cdad8d70243b2168a1aae62'
$gogWrapperHash = '4343428b4977a6145525ba12053c7b6188df2efbdc1c8e8136205d3a593be8fe'
$snapshotScope = 'top-level *.dll, *.exe, *.ini; plugins/**/*.dll'

$gameDir = Resolve-GameDir -Root $root -Game $Game
$exePath = Join-Path $gameDir 'SILENT HILL 4.exe'
if (-not (Test-Path -LiteralPath $exePath)) {
    throw "not the Silent Hill 4 folder (no SILENT HILL 4.exe): $gameDir"
}

$dllPath = if ($Dll) { $Dll } else { Join-Path $root 'build\sh4_60fps.dll' }
if (-not (Test-Path -LiteralPath $dllPath)) {
    throw "built DLL not found: $dllPath (run cmd /c build.bat)"
}
$dllPath = (Resolve-Path -LiteralPath $dllPath).Path

$newHash = Get-Sha256 $dllPath
$newSize = (Get-Item -LiteralPath $dllPath).Length
$version = (Get-Item -LiteralPath $dllPath).VersionInfo.FileVersion

Assert-GameClosed $exePath

$exeHash = Get-Sha256 $exePath
$sitesPath = Join-Path $root 'data\sites.json'
if (Test-Path -LiteralPath $sitesPath) {
    $expectedExeHash = (Get-Content -LiteralPath $sitesPath -Raw | ConvertFrom-Json).game.sha256
    if ($exeHash -ne $expectedExeHash) {
        Write-Warning "exe sha256 $exeHash does not match data/sites.json ($expectedExeHash); the DLL will verify every site at runtime"
    }
}

$target = Join-Path $gameDir 'd3d8.dll'
$upstream = Join-Path $gameDir $upstreamName
$manifestPath = Join-Path $gameDir $manifestName
$iniPath = Join-Path $gameDir $iniName

if (Test-Path -LiteralPath $manifestPath) {
    # Upgrade in place: the chain below us is already described by the manifest.
    $manifest = Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
    $current = Get-Sha256 $target
    if ($current -ne $manifest.installed_sha256) {
        throw "d3d8.dll hash $current does not match the installed manifest ($($manifest.installed_sha256)); refusing to overwrite an unknown module"
    }
    if (-not (Test-Path -LiteralPath $upstream)) {
        throw "$upstreamName is missing; the chain could not be restored on uninstall. Restore the game folder before upgrading"
    }

    Copy-DllAtomically -Source $dllPath -Target $target -StagingName $stagingName -ExpectedHash $newHash
    if ((Get-Sha256 $target) -ne $newHash) {
        throw "post-install hash check failed for $target"
    }

    $history = @()
    if ($manifest.PSObject.Properties['history']) { $history = @($manifest.history) }
    $history += [ordered]@{
        replaced_at = (Get-Date).ToString('o')
        sha256 = $manifest.installed_sha256
        version = $manifest.version
    }
    $manifest.installed_sha256 = $newHash
    $manifest.installed_size = $newSize
    $manifest.version = $version
    $manifest.installed_at = (Get-Date).ToString('o')
    if ($manifest.PSObject.Properties['history']) {
        $manifest.history = $history
    } else {
        $manifest | Add-Member -NotePropertyName history -NotePropertyValue $history
    }
    $manifest | ConvertTo-Json -Depth 10 | Set-Content -LiteralPath $manifestPath -Encoding UTF8

    Write-Output "install: upgraded in place, d3d8.dll $current -> $newHash ($version)"
    Save-ManifestCopy -Root $root -ManifestPath $manifestPath -Reason 'upgrade'
} else {
    if (-not (Test-Path -LiteralPath $target)) {
        throw "no d3d8.dll in $gameDir; this is not the expected install layout"
    }
    $current = Get-Sha256 $target
    $currentSize = (Get-Item -LiteralPath $target).Length

    if ($current -eq $newHash) {
        throw "d3d8.dll is already this build but there is no $manifestName; sh4-60fps cannot know what to uninstall to, restore the folder by hand"
    }
    if (Test-Path -LiteralPath $upstream) {
        throw "$upstreamName already exists and no manifest explains it; refusing to guess the chain"
    }

    $identity = switch ($current) {
        $frameworkHash { 'SH4Framework (sh4modloader)' }
        $gogWrapperHash { 'GOG DirectX 8 wrapper' }
        default { $null }
    }
    if (-not $identity) {
        if (-not $Force) {
            throw "unknown d3d8.dll sha256 $current ($currentSize bytes); rerun with -Force only after deciding to keep a backup"
        }
        $backup = Join-Path $root ("local\d3d8-unknown-{0}.dll" -f $current.Substring(0, 12))
        $local = Split-Path -Parent $backup
        if (-not (Test-Path -LiteralPath $local)) {
            New-Item -ItemType Directory -Path $local | Out-Null
        }
        Copy-Item -LiteralPath $target -Destination $backup -Force
        if ((Get-Sha256 $backup) -ne $current) {
            throw "backup hash check failed for $backup"
        }
        Write-Output "install: backed up unknown d3d8.dll to $backup"
        $identity = 'unknown (backed up in local\)'
    }

    $snapshot = Get-StackSnapshot -GameDir $gameDir -Excluded $excludedRelative

    $iniCreated = $false
    Rename-Item -LiteralPath $target -NewName $upstreamName
    try {
        Copy-DllAtomically -Source $dllPath -Target $target -StagingName $stagingName -ExpectedHash $newHash

        if ((Get-Sha256 $target) -ne $newHash) {
            throw "post-install hash check failed for $target"
        }
        if ((Get-Sha256 $upstream) -ne $current) {
            throw "post-rename hash check failed for $upstream"
        }

        if (-not (Test-Path -LiteralPath $iniPath)) {
            Copy-Item -LiteralPath (Join-Path $root 'dist-files\sh4_60fps.ini') -Destination $iniPath
            $iniCreated = $true

            # Keep test telemetry out of the game folder. Existing inis are left alone.
            $telemetryDir = Join-Path $root 'local\telemetry'
            $iniText = Get-Content -LiteralPath $iniPath -Raw
            $iniText = [regex]::Replace($iniText, '(?m)^dir\s*=.*$', 'dir          = ' + $telemetryDir)
            Set-Content -LiteralPath $iniPath -Value $iniText -Encoding ascii
        }

        $manifest = [ordered]@{
            schema = 1
            tool = 'sh4-60fps'
            version = $version
            installed_at = (Get-Date).ToString('o')
            game_dir = $gameDir
            exe_sha256 = $exeHash
            installed_dll = 'd3d8.dll'
            installed_sha256 = $newHash
            installed_size = $newSize
            previous = [ordered]@{
                name = 'd3d8.dll'
                sha256 = $current
                size = $currentSize
                identity = $identity
                renamed_to = $upstreamName
            }
            ini_created = $iniCreated
            snapshot_scope = $snapshotScope
            snapshot = $snapshot
        }
        $manifest | ConvertTo-Json -Depth 10 | Set-Content -LiteralPath $manifestPath -Encoding UTF8
    } catch {
        $failure = $_
        Remove-Item -LiteralPath $manifestPath -Force -ErrorAction SilentlyContinue
        if ($iniCreated -and (Test-Path -LiteralPath $iniPath)) {
            Remove-Item -LiteralPath $iniPath -Force -ErrorAction SilentlyContinue
        }
        Remove-Item -LiteralPath (Join-Path $gameDir $stagingName) -Force -ErrorAction SilentlyContinue
        if (Test-Path -LiteralPath $target) {
            Remove-Item -LiteralPath $target -Force -ErrorAction SilentlyContinue
        }
        if (Test-Path -LiteralPath $upstream) {
            Rename-Item -LiteralPath $upstream -NewName 'd3d8.dll' -ErrorAction SilentlyContinue
        }
        throw "install failed and the folder was rolled back: $($failure.Exception.Message)"
    }

    Write-Output "install: $identity -> $upstreamName"
    Write-Output "install: d3d8.dll <- $dllPath"
    Write-Output "install: d3d8.dll sha256 $newHash ($version)"
    Write-Output "install: $iniName $(if ($iniCreated) { 'created from dist-files' } else { 'kept as it was' })"
    Write-Output "install: manifest $manifestPath"
    Save-ManifestCopy -Root $root -ManifestPath $manifestPath -Reason 'install'
}

if ((Get-Sha256 $exePath) -ne $exeHash) {
    throw "the exe changed during installation; this script must never touch it"
}
Write-Output 'install: done; start the game from its normal shortcut'
