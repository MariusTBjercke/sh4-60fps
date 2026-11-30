<#
.SYNOPSIS
  Check the repository's own invariants. No CI here; this is the CI.

.DESCRIPTION
  Checks, in order:
    1. data/sites.json parses, has the required fields, and byte widths match.
    2. tools/verify-sites.py passes when an exe is reachable (config.local.toml or -Game).
    3. docs/plans/progress.json parses (when present; docs/plans is local only).
    4. .agents/skills and .claude/skills agree (sync-agent-skills.ps1 -Check).
    5. Every skill is listed in AGENTS.md's "Specialist passes" table.
    6. No tracked file contains a machine path or a game binary.

  -Game <path> overrides the exe in config.local.toml. -SkipGame skips check 2.
#>
param(
    [string]$Game,
    [switch]$SkipGame
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$failed = 0

function Pass([string]$message) { Write-Output "PASS  $message" }
function Fail([string]$message) { Write-Output "FAIL  $message"; $script:failed++ }

# 1. sites.json
$sitesPath = Join-Path $root 'data\sites.json'
try {
    $sites = Get-Content -LiteralPath $sitesPath -Raw | ConvertFrom-Json
    $required = @('id', 'section', 'rva', 'va', 'width', 'original', 'patched', 'knob')
    $problems = @()
    foreach ($site in $sites.sites) {
        foreach ($field in $required) {
            if ($null -eq $site.$field) { $problems += "$($site.id): missing $field" }
        }
        $bytes = ($site.original -split '\s+').Count
        if ($bytes -ne $site.width) { $problems += "$($site.id): original has $bytes bytes, width $($site.width)" }
        if ((($site.patched -split '\s+').Count) -ne $site.width) { $problems += "$($site.id): patched width differs" }
    }
    if ($problems.Count -eq 0) { Pass "data/sites.json: $($sites.sites.Count) sites valid" }
    else { $problems | ForEach-Object { Fail "data/sites.json: $_" } }
}
catch {
    Fail "data/sites.json: $($_.Exception.Message)"
}

# 2. signature verifier
if (-not $SkipGame) {
    $exe = $Game
    if (-not $exe) {
        $config = Join-Path $root 'config.local.toml'
        if (Test-Path -LiteralPath $config) {
            $match = Select-String -LiteralPath $config -Pattern "^\s*exe\s*=\s*'(.+)'" -AllMatches |
                Select-Object -First 1
            if ($match) { $exe = $match.Matches[0].Groups[1].Value }
        }
    }
    if (-not $exe) {
        Write-Output 'SKIP  verify-sites: no config.local.toml and no -Game'
    }
    elseif (-not (Test-Path -LiteralPath $exe)) {
        Write-Output "SKIP  verify-sites: exe not found at $exe"
    }
    else {
        $output = & python -I (Join-Path $root 'tools\verify-sites.py') --exe $exe 2>&1
        $output | ForEach-Object { Write-Output "      $_" }
        if ($LASTEXITCODE -eq 0) { Pass 'verify-sites: all sites ok' }
        else { Fail 'verify-sites: one or more sites do not match' }
    }
}

# 3. progress.json (docs/plans is git-ignored: only checked where it exists)
$progressPath = Join-Path $root 'docs\plans\progress.json'
if (-not (Test-Path -LiteralPath $progressPath)) {
    Write-Output 'SKIP  progress.json: docs/plans is local only'
}
else { try {
    $progress = Get-Content -LiteralPath $progressPath -Raw | ConvertFrom-Json
    $bad = @()
    foreach ($item in $progress.items) {
        foreach ($field in @('id', 'title', 'status', 'verify')) {
            if (-not $item.$field) { $bad += "item $($item.id): missing $field" }
        }
        if ($item.status -notin @('todo', 'in_progress', 'done', 'blocked')) {
            $bad += "item $($item.id): unknown status '$($item.status)'"
        }
    }
    if ($bad.Count -eq 0) { Pass "progress.json: $($progress.items.Count) items valid" }
    else { $bad | ForEach-Object { Fail "progress.json: $_" } }
}
catch {
    Fail "progress.json: $($_.Exception.Message)"
} }

# 4. skill trees
$sync = & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $root 'tools\sync-agent-skills.ps1') -Check 2>&1
$sync | ForEach-Object { Write-Output "      $_" }
if ($LASTEXITCODE -eq 0) { Pass 'agent skills: trees in sync' }
else { Fail 'agent skills: .agents/skills and .claude/skills differ' }

# 5. every skill listed in AGENTS.md
$agents = Get-Content -LiteralPath (Join-Path $root 'AGENTS.md') -Raw
$missing = @()
Get-ChildItem -LiteralPath (Join-Path $root '.agents\skills') -Directory | ForEach-Object {
    if ($agents -notmatch [regex]::Escape("``$($_.Name)``")) { $missing += $_.Name }
}
if ($missing.Count -eq 0) { Pass 'AGENTS.md: every skill listed' }
else { $missing | ForEach-Object { Fail "AGENTS.md: skill '$_' is not in Specialist passes" } }

# 6. no machine paths or game binaries in tracked files
$tracked = @()
if (Test-Path -LiteralPath (Join-Path $root '.git')) {
    $tracked = & git -C $root ls-files
}
$badFiles = @()
foreach ($file in $tracked) {
    if ($file -match '(?i)\.(exe|dll|bin|pdb|obj)$' -and $file -notmatch '^dist-files/') {
        $badFiles += "$file (binary)"
        continue
    }
    if ($file -notmatch '(?i)\.(md|json|py|ps1|c|h|def|ini|toml|txt|yml|yaml|bat|gitattributes|gitignore|gitmessage|editorconfig)$' -and
        $file -notmatch '(^|/)(LICENSE|CHANGELOG\.md)$') {
        continue
    }
    # This script contains the patterns it searches for.
    if ($file -eq 'tools/check-repo.ps1') { continue }
    $full = Join-Path $root $file
    if (-not (Test-Path -LiteralPath $full)) { continue }
    $text = Get-Content -LiteralPath $full -Raw -ErrorAction SilentlyContinue
    if ($null -eq $text) { continue }
    if ($text -match 'C:\\Users\\|D:\\Program Files|GOG Galaxy') {
        $badFiles += "$file (machine path)"
    }
}
if ($badFiles.Count -eq 0) { Pass 'repository: no machine paths or binaries tracked' }
else { $badFiles | ForEach-Object { Fail "repository: $_" } }

Write-Output ''
if ($failed -eq 0) { Write-Output 'all checks passed'; exit 0 }
Write-Output "$failed check(s) failed"; exit 1
