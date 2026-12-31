# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Which tinkerglass can install this mod's release, and the CI pin that decides it.
#
# A release archive records the SDK of the platform commit .github/workflows/ci.yml pins; the app
# installs it only where its own SDK has the same major and is no older (docs/mods.md, "version
# compatibility"), and mod.json's sdk range must be met as well. So the pin should be the oldest
# platform that has what the mod uses, and once a stable tinkerglass can install mods from other
# repositories, a stable release commit.
#
#   -Action Check  (default) compare the pin and mod.json's sdk with the latest stable release.
#                  Exit 0: stable can install the release; 2: stable cannot install mods from other
#                  repositories yet, so for now only development builds can (the release is the
#                  same either way and installs on a later stable that can); 3: stable can, but not this
#                  release (its SDK is older or another major); 1: something could not be read.
#                  tools/release.ps1 runs it before tagging.
#   -Action Pin    move the pin in ci.yml (and mod.json's sdk to match) to the latest stable
#                  release, after a Yes/No. Changes only the two local files: commit them and let CI
#                  pass before releasing.
#
# GitHub's API is read without a token (60 requests an hour) unless GITHUB_TOKEN is set; file
# contents come from raw.githubusercontent.com.
#
# Windows PowerShell 5.1: keep this file ASCII (it is read in the ANSI code page without a BOM).

param(
    [ValidateSet('Check', 'Pin')][string]$Action = 'Check'
)

$ErrorActionPreference = 'Continue'
try { [Console]::OutputEncoding = [Text.Encoding]::UTF8 } catch {}
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$Repo = Split-Path -Parent $PSScriptRoot
$Platform = 'tinkerglass-org/tinkerglass'
$CiFile = Join-Path $Repo '.github\workflows\ci.yml'
$ModFile = Join-Path $Repo 'mod.json'

function Write-Step([string]$s) { Write-Host ''; Write-Host "== $s" -ForegroundColor Cyan }
function Write-Ok([string]$s) { Write-Host "  ok    $s" -ForegroundColor Green }
function Write-Warn([string]$s) { Write-Host "  WARN  $s" -ForegroundColor Yellow }
function Write-Info([string]$s) { Write-Host "        $s" }
function Stop-Run([string]$s) {
    Write-Host ''
    Write-Host "STOPPED: $s" -ForegroundColor Red
    Write-Host 'Nothing was changed.' -ForegroundColor Red
    exit 1
}

$Headers = @{ 'User-Agent' = 'tinkerglass-mod-tasks'; 'Accept' = 'application/vnd.github+json' }
if ($env:GITHUB_TOKEN) { $Headers['Authorization'] = "Bearer $env:GITHUB_TOKEN" }

function Get-GitHub([string]$path) {
    try {
        return Invoke-RestMethod -Uri "https://api.github.com/$path" -Headers $Headers -TimeoutSec 20
    } catch {
        $code = 0
        if ($_.Exception.Response) { $code = [int]$_.Exception.Response.StatusCode }
        if ($code -eq 404) { return $null }
        Stop-Run "GitHub API $path answered: $($_.Exception.Message)"
    }
}

# A file of the platform at a commit or tag: its text, or $null when it is not there
function Get-PlatformFile([string]$ref, [string]$path) {
    try {
        $r = Invoke-WebRequest -UseBasicParsing -Uri "https://raw.githubusercontent.com/$Platform/$ref/$path" `
            -Headers @{ 'User-Agent' = 'tinkerglass-mod-tasks' } -TimeoutSec 20
        return [string]$r.Content
    } catch {
        $code = 0
        if ($_.Exception.Response) { $code = [int]$_.Exception.Response.StatusCode }
        if ($code -eq 404) { return $null }
        Stop-Run "reading $path at $ref answered: $($_.Exception.Message)"
    }
}

# The SDK version the platform at ref builds with (contract/device.json)
function Get-Sdk([string]$ref) {
    $t = Get-PlatformFile $ref 'contract/device.json'
    if (-not $t) { Stop-Run "contract/device.json is not in $Platform at $ref." }
    $v = "$(($t | ConvertFrom-Json).sdk)"
    if ($v -notmatch '^\d+\.\d+\.\d+$') { Stop-Run "the SDK version at $ref is '$v', not x.y.z." }
    return [version]$v
}

# ---- the pin -----------------------------------------------------------------------------------

Write-Step 'The CI pin (.github/workflows/ci.yml)'
$ci = [IO.File]::ReadAllText($CiFile)
$shas = @()
$shas += [regex]::Matches($ci, "$([regex]::Escape($Platform))/\S+@([0-9a-f]{40})") | ForEach-Object { $_.Groups[1].Value }
$shas += [regex]::Matches($ci, '(?m)^\s*ref:\s*([0-9a-f]{40})\s*$') | ForEach-Object { $_.Groups[1].Value }
$pins = @($shas | Sort-Object -Unique)
if ($pins.Count -eq 0) { Stop-Run "ci.yml names no $Platform commit." }
if ($pins.Count -gt 1) { Stop-Run "ci.yml pins $Platform at $($pins.Count) different commits ($($pins -join ', ')): the tests and the build must use one." }
$Pin = $pins[0]
$PinSdk = Get-Sdk $Pin
Write-Ok "$($shas.Count) place(s) pin $Platform at $($Pin.Substring(0,8)), SDK $PinSdk"

$mod = [IO.File]::ReadAllText($ModFile)
$range = "$(($mod | ConvertFrom-Json).sdk)"
if ($range -notmatch '^\s*(\^|~|>=)?\s*(\d+\.\d+\.\d+)') { Stop-Run "mod.json's sdk '$range' does not start with a version this script reads (^x.y.z)." }
$RangeLow = [version]$Matches[2]
Write-Ok "mod.json sdk $range"
# An install needs both: the range, and an app SDK no older than the archive's
$Need = if ($RangeLow -gt $PinSdk) { $RangeLow } else { $PinSdk }
if ($RangeLow.Major -ne $PinSdk.Major) {
    Write-Warn "mod.json asks for SDK $($RangeLow.Major).x but the pin builds with $PinSdk."
} elseif ($RangeLow -ne $PinSdk) {
    Write-Warn "mod.json's sdk starts at $RangeLow but the archive is built with ${PinSdk}: installs need $Need. Make them the same."
}
Write-Info "a release built now installs where the SDK is $Need or newer, below $($Need.Major + 1).0.0"

# ---- the latest stable release -----------------------------------------------------------------

Write-Step "Latest stable $Platform"
$rel = Get-GitHub "repos/$Platform/releases/latest"
if (-not $rel) { Stop-Run "$Platform has no stable release." }
$Tag = "$($rel.tag_name)"
$ref = Get-GitHub "repos/$Platform/git/ref/tags/$Tag"
if (-not $ref) { Stop-Run "the tag $Tag is not found." }
$StableSha = "$($ref.object.sha)"
if ("$($ref.object.type)" -eq 'tag') { $StableSha = "$((Get-GitHub "repos/$Platform/git/tags/$StableSha").object.sha)" }
$StableSdk = Get-Sdk $StableSha
# The reusable release workflow came with installs from mod repositories: a stable without it
# has no way to install this mod at all
$StableMods = [bool](Get-PlatformFile $StableSha '.github/workflows/mod-release.yml')
$published = ([datetime]$rel.published_at).ToString('yyyy-MM-dd')
Write-Ok "$Tag ($published), commit $($StableSha.Substring(0,8)), SDK $StableSdk"

$verdict = 0
if (-not $StableMods) {
    Write-Info "$Tag installs no mods from other repositories yet; a stable that does will install this release."
    $verdict = 2
} elseif ($StableSdk.Major -ne $Need.Major -or $StableSdk -lt $Need) {
    Write-Warn "$Tag (SDK $StableSdk) cannot install a release that needs SDK $Need."
    $verdict = 3
} else {
    Write-Ok "$Tag can install a release built with this pin."
    if ($Pin -ne $StableSha) { Write-Info "the pin is not $Tag itself; the 'TinkerGlass: Pin CI to stable' task moves it there." }
}

if ($Action -eq 'Check') { exit $verdict }

# ---- Pin: move ci.yml and mod.json to the stable release ---------------------------------------

Write-Step "Pin to $Tag"
if (-not $StableMods) {
    Write-Host "Keeping the pin at $($Pin.Substring(0,8)) (SDK $PinSdk): $Tag cannot build or install mods from other repositories."
    exit 0
}
$newRange = "^$StableSdk"
if ($Pin -eq $StableSha -and $range -eq $newRange) { Write-Ok "already pinned to $Tag with sdk $newRange"; exit 0 }
if ($StableSdk.Major -ne $PinSdk.Major) {
    Write-Warn "$Tag is SDK $StableSdk, another major than the pin's ${PinSdk}: expect changes to the code, not only to the pin."
}
Write-Info "ci.yml:   $($Pin.Substring(0,8)) (SDK $PinSdk) -> $($StableSha.Substring(0,8)) ($Tag, SDK $StableSdk), $($shas.Count) place(s)"
Write-Info "mod.json: sdk $range -> $newRange"
if ($StableSdk -lt $PinSdk) {
    Write-Warn "$Tag is older than the pin: CI's build and strict check will tell whether the mod uses anything $Tag lacks."
}
Write-Host ''
$a = Read-Host 'Change these two files here (nothing is committed or pushed)? [y/N]'
if ($a -notmatch '^\s*(y|yes)\s*$') { Write-Host 'Not changed.'; exit 0 }

$utf8 = New-Object Text.UTF8Encoding $false
[IO.File]::WriteAllText($CiFile, $ci.Replace($Pin, $StableSha), $utf8)
$mod2 = [regex]::Replace($mod, '("sdk"\s*:\s*")[^"]*(")', "`${1}$newRange`${2}", 1)
[IO.File]::WriteAllText($ModFile, $mod2, $utf8)
Write-Ok 'ci.yml and mod.json changed'
Write-Info 'Next: commit them on a branch and let CI pass (its tests, strict check and build use the new pin),'
Write-Info "then try the mod on goggles running $Tag before releasing."
exit 0
