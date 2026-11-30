# Helpers shared by tools\install.ps1 and tools\uninstall.ps1.
# Dot-source from a script in tools\: . (Join-Path $PSScriptRoot 'install-common.ps1')

function Get-Sha256([string]$Path) {
    (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()
}

function Get-ConfigValue([string]$Root, [string]$Section, [string]$Key) {
    $config = Join-Path $Root 'config.local.toml'
    if (-not (Test-Path -LiteralPath $config)) { return $null }

    $inSection = $false
    $pattern = '^\s*' + [regex]::Escape($Key) + '\s*=\s*(?:\x27(.*)\x27|"(.*)")\s*$'
    foreach ($line in Get-Content -LiteralPath $config) {
        $trimmed = $line.Trim()
        if ($trimmed -match '^\[(.+)\]$') {
            $inSection = ($matches[1] -eq $Section)
            continue
        }
        if (-not $inSection) { continue }
        if ($trimmed -match $pattern) {
            if ($matches[1]) { return $matches[1] }
            return $matches[2]
        }
    }
    return $null
}

function Resolve-GameDir([string]$Root, [string]$Game) {
    $dir = if ($Game) { $Game } else { Get-ConfigValue $Root 'game' 'dir' }
    if (-not $dir) {
        throw "no game folder: pass -Game or set [game].dir in config.local.toml"
    }
    if (-not (Test-Path -LiteralPath $dir -PathType Container)) {
        throw "game folder not found: $dir"
    }
    return (Resolve-Path -LiteralPath $dir).Path
}

function Assert-GameClosed([string]$ExePath) {
    $running = @(Get-Process -ErrorAction SilentlyContinue | Where-Object {
        try { $_.Path -eq $ExePath } catch { $false }
    })
    if ($running.Count -gt 0) {
        throw "the game is running (pid $($running.Id -join ', ')); close it before installing or uninstalling"
    }
}

# Hashes the module stack the installer promises to restore: top-level DLLs,
# EXEs and INIs plus plugins\**\*.dll. Saves and data are never touched.
function Get-StackSnapshot([string]$GameDir, [string[]]$Excluded) {
    $files = @()
    $files += Get-ChildItem -LiteralPath $GameDir -File | Where-Object {
        $_.Extension -in '.dll', '.exe', '.ini'
    }
    $plugins = Join-Path $GameDir 'plugins'
    if (Test-Path -LiteralPath $plugins) {
        $files += Get-ChildItem -LiteralPath $plugins -File -Filter '*.dll'
        foreach ($directory in Get-ChildItem -LiteralPath $plugins -Directory) {
            $files += Get-ChildItem -LiteralPath $directory.FullName -File -Filter '*.dll'
        }
    }

    $snapshot = [ordered]@{}
    foreach ($file in $files) {
        $relative = $file.FullName.Substring($GameDir.Length + 1).Replace('\', '/')
        if ($Excluded -contains $relative) { continue }
        $snapshot[$relative] = Get-Sha256 $file.FullName
    }
    Write-Output -NoEnumerate $snapshot
}

function Save-ManifestCopy([string]$Root, [string]$ManifestPath, [string]$Reason) {
    $local = Join-Path $Root 'local'
    if (-not (Test-Path -LiteralPath $local)) {
        New-Item -ItemType Directory -Path $local | Out-Null
    }
    $stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    $copy = Join-Path $local "install-manifest-$Reason-$stamp.json"
    Copy-Item -LiteralPath $ManifestPath -Destination $copy -Force
    Write-Output "manifest copy: $copy"
}

# Copy through a sibling staging file and rename over the target, so a failed or
# interrupted copy cannot leave a truncated d3d8.dll in the game folder.
function Copy-DllAtomically([string]$Source, [string]$Target, [string]$StagingName, [string]$ExpectedHash) {
    $staging = Join-Path (Split-Path -Parent $Target) $StagingName
    Remove-Item -LiteralPath $staging -Force -ErrorAction SilentlyContinue

    Copy-Item -LiteralPath $Source -Destination $staging -Force
    if ((Get-Sha256 $staging) -ne $ExpectedHash) {
        Remove-Item -LiteralPath $staging -Force -ErrorAction SilentlyContinue
        throw "staged copy hash check failed: $staging"
    }
    Move-Item -LiteralPath $staging -Destination $Target -Force
}
