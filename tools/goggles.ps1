# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Put this mod on the goggles from a tinkerglass checkout, with every check first and a Yes/No
# before anything changes on the goggles. The VS Code tasks in .vscode/tasks.json run it.
#
#   -Action Push     install this checkout's build of the mod with the working tree's platform
#                    (tg dev push): the review, Yes/No, then tg stop and the install, so the new
#                    version starts fresh. Run it again after each change.
#   -Action Install  install the mod as its release ZIP with the platform alone (tg dev build
#                    --core-only, tg dev pack, tg install), the way docs/mods.md describes for a ZIP.
#   -Action Rollback swap back to the version installed before (tg rollback).
#
# Every install is permanent: tinkerglass has no temporary install in RAM any more (its CHANGELOG,
# "Every install is permanent"). Rollback is the way back.
#   -Action Logs     follow the mod's log (tg logs -f); end it with Ctrl+C.
#   -Action StopAdb  only stop the adb server.
#
# Every action stops the adb server when it ends, so the tinkerglass web app (WebUSB) can connect.
# A task ended by VS Code's bin icon is killed before it can: run StopAdb then.
#
# Push and Install install tinkerglass itself along with the mod, built from a tinkerglass tree:
# -TgDir, else $env:TINKERGLASS_DIR, else the tasks' own tree ..\Tinkerglass\tinkerglass-dev, a
# git worktree on tinkerglass main the script offers to make from your checkout (so a branch you
# work on there, such as a Core pull request, is never installed). Before building, it refuses a
# tree with Core that is not on tinkerglass main and offers to move its own tree to the latest
# main. This repository must be linked into the tree as mods-external\<id> (a junction); the
# script offers to make the link.
#
# Windows PowerShell 5.1: keep this file ASCII (it is read in the ANSI code page without a BOM).

param(
    [Parameter(Mandatory = $true)][ValidateSet('Push', 'Install', 'Rollback', 'Logs', 'StopAdb')][string]$Action,
    [string]$TgDir
)

$ErrorActionPreference = 'Continue'   # native stderr must not end the script; exit codes are checked
try { [Console]::OutputEncoding = [Text.Encoding]::UTF8 } catch {}
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$Repo = Split-Path -Parent $PSScriptRoot
$ModId = (Get-Content -Raw -Path (Join-Path $Repo 'mod.json') | ConvertFrom-Json).id
$DevTree = Join-Path (Split-Path -Parent $Repo) 'Tinkerglass\tinkerglass-dev'

function Write-Step([string]$s) { Write-Host ''; Write-Host "== $s" -ForegroundColor Cyan }
function Write-Ok([string]$s) { Write-Host "  ok    $s" -ForegroundColor Green }
function Write-Warn([string]$s) { Write-Host "  WARN  $s" -ForegroundColor Yellow }
function Stop-Run([string]$s) {
    Write-Host ''
    Write-Host "STOPPED: $s" -ForegroundColor Red
    Write-Host 'Nothing was changed on the goggles by this step.' -ForegroundColor Red
    exit 1
}

# Yes/No, No by default: only y or yes goes on
function Confirm-Step([string]$question) {
    Write-Host ''
    $a = Read-Host "$question [y/N]"
    return ($a -match '^\s*(y|yes)\s*$')
}

# Runs tg from the checkout, shows its output as it comes and returns it with the exit code
function Invoke-Tg([string[]]$TgArgs, [switch]$Quiet) {
    $lines = New-Object System.Collections.Generic.List[string]
    & node (Join-Path $TgDir 'bin\tg.js') @TgArgs 2>&1 | ForEach-Object {
        $s = "$_"
        if (-not $Quiet) { Write-Host "  $s" }
        $lines.Add($s)
    }
    return [pscustomobject]@{ Code = $LASTEXITCODE; Lines = $lines.ToArray(); Text = ($lines.ToArray() -join "`n") }
}

# ---- checks: this PC ---------------------------------------------------------------------------

function Test-TgTree([string]$c) {
    return ($c -and (Test-Path (Join-Path $c 'bin\tg.js')) -and (Test-Path (Join-Path $c 'contract\device.json')))
}

function Invoke-GitTg([string]$dir, [string[]]$GitArgs) {
    $out = @(& git -C $dir @GitArgs 2>&1 | ForEach-Object { "$_" })
    return [pscustomobject]@{ Code = $LASTEXITCODE; Text = ($out -join "`n").Trim() }
}

function Install-TgPackages([string]$dir) {
    Write-Host "  corepack pnpm install --frozen-lockfile (in $dir)"
    Push-Location $dir
    try { & corepack pnpm install --frozen-lockfile 2>&1 | ForEach-Object { Write-Host "  $_" } } finally { Pop-Location }
    if ($LASTEXITCODE -ne 0) { Stop-Run "installing the packages of $dir failed (output above)." }
}

# The tree the tasks build tinkerglass from: -TgDir or TINKERGLASS_DIR when given, else the
# tasks' own tree $DevTree, kept on tinkerglass main and apart from any checkout you work on
# (a branch there would put its unmerged Core on the goggles).
function Find-Checkout {
    foreach ($c in @($TgDir, $env:TINKERGLASS_DIR)) {
        if ($c) {
            if (Test-TgTree $c) { return (Resolve-Path $c).Path }
            Stop-Run "$c is not a tinkerglass checkout."
        }
    }
    if (Test-TgTree $DevTree) { return (Resolve-Path $DevTree).Path }
    $parent = Split-Path -Parent $Repo
    $src = @((Join-Path $parent 'Tinkerglass\tinkerglass'), (Join-Path $parent 'tinkerglass')) |
        Where-Object { (Test-TgTree $_) -and (Test-Path (Join-Path $_ '.git')) } | Select-Object -First 1
    if (-not $src) { Stop-Run "no tinkerglass checkout found to make $DevTree from. Clone tinkerglass beside this repository, or pass -TgDir." }
    Write-Step 'The tasks'' own tinkerglass tree'
    Write-Host "  The tasks build tinkerglass from a tree of their own on tinkerglass main, so your checkout"
    Write-Host "  ($src, its branch and its changes) is never built or installed."
    if (-not (Confirm-Step "Make it now: a git worktree of that checkout at $DevTree, on origin/main, with its packages?")) {
        Stop-Run 'no tinkerglass tree for the tasks.'
    }
    $f = Invoke-GitTg $src @('fetch', 'origin')
    if ($f.Code -ne 0) { Write-Host $f.Text; Stop-Run 'git fetch origin failed (output above).' }
    $w = Invoke-GitTg $src @('worktree', 'add', '--detach', $DevTree, 'origin/main')
    if ($w.Code -ne 0) { Write-Host $w.Text; Stop-Run 'git worktree add failed (output above).' }
    Install-TgPackages $DevTree
    return (Resolve-Path $DevTree).Path
}

# Push and Install put the tree's Core on the goggles: only Core that is on tinkerglass main, and
# the latest unless you choose otherwise
function Test-Platform {
    Write-Step 'tinkerglass to build (Core that is on tinkerglass main only)'
    $f = Invoke-GitTg $TgDir @('fetch', 'origin')
    if ($f.Code -ne 0) { Write-Host $f.Text; Stop-Run "git fetch origin failed in $TgDir (output above)." }
    $head = (Invoke-GitTg $TgDir @('rev-parse', 'HEAD')).Text
    $main = (Invoke-GitTg $TgDir @('rev-parse', 'origin/main')).Text
    $branch = (Invoke-GitTg $TgDir @('symbolic-ref', '--quiet', '--short', 'HEAD')).Text
    $where = if ($branch) { "branch $branch" } else { 'detached' }
    if ((Invoke-GitTg $TgDir @('merge-base', '--is-ancestor', 'HEAD', 'origin/main')).Code -ne 0) {
        Stop-Run "$TgDir ($where, $($head.Substring(0,8))) has commits that are not on tinkerglass main: it would install unmerged Core. Use the tasks' own tree (leave -TgDir and TINKERGLASS_DIR unset)."
    }
    $dirty = (Invoke-GitTg $TgDir @('status', '--porcelain', '--untracked-files=no')).Text
    if ($dirty) { Stop-Run "$TgDir has uncommitted changes to tinkerglass: it would install them. Commit, stash or discard them first." }
    $info = (Invoke-GitTg $TgDir @('log', '-1', '--format=%cs %s', 'origin/main')).Text
    if ($head -eq $main) { Write-Ok "latest main: $($main.Substring(0,8)) ($info)"; return }
    $behind = (Invoke-GitTg $TgDir @('rev-list', '--count', 'HEAD..origin/main')).Text
    Write-Warn "$TgDir is $behind commit(s) behind main; latest main is $($main.Substring(0,8)) ($info)."
    $own = ((Resolve-Path $DevTree -ErrorAction SilentlyContinue).Path -eq $TgDir) -and -not $branch
    if ($own -and (Confirm-Step 'Move the tasks'' tree to the latest main?')) {
        $c = Invoke-GitTg $TgDir @('checkout', '--detach', 'origin/main')
        if ($c.Code -ne 0) { Write-Host $c.Text; Stop-Run 'git checkout failed (output above).' }
        Install-TgPackages $TgDir
        Write-Ok "latest main: $($main.Substring(0,8))"
    } else {
        Write-Ok "building $($head.Substring(0,8)), $behind behind main"
    }
}

function Test-Pc {
    Write-Step 'This PC'
    $node = Get-Command node -ErrorAction SilentlyContinue
    if (-not $node) { Stop-Run 'Node.js is not installed (tinkerglass needs Node 24 or newer).' }
    $v = (& node --version) -replace '^v', ''
    if ([int]($v.Split('.')[0]) -lt 24) { Stop-Run "Node $v is too old: tinkerglass needs 24 or newer." }
    Write-Ok "node $v"
    Write-Ok "tinkerglass checkout: $TgDir"
    if (-not (Test-Path (Join-Path $TgDir 'node_modules'))) {
        Stop-Run "the checkout's packages are not installed: run 'corepack pnpm install' in $TgDir"
    }

    # the mod must be this repository, linked in, not an old copy
    $link = Join-Path $TgDir "mods-external\$ModId"
    $item = Get-Item -Force -LiteralPath $link -ErrorAction SilentlyContinue
    $target = if ($item -and $item.Target) { "$(@($item.Target)[0])" -replace '^\\\\\?\\', '' } else { '' }
    if ($item -and ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) -and
        ($target.TrimEnd('\') -ne $Repo.TrimEnd('\'))) {
        # a link left from an earlier place of this repository (renamed or moved folder)
        Write-Warn "$link links to $target, not to this repository."
        if (-not (Confirm-Step "Point it at this repository instead ($Repo)? Only the link changes.")) { Stop-Run 'the mod is linked elsewhere.' }
        cmd /c rmdir "$link" | Out-Null    # removes the junction itself, never what it points to
        if (Test-Path -LiteralPath $link) { Stop-Run "could not remove the old link $link." }
    }
    if (-not (Test-Path (Join-Path $link 'mod.json'))) {
        Write-Warn "$link does not exist: tg cannot see this mod."
        if (-not (Confirm-Step "Link it to this repository (a junction: $link -> $Repo)?")) { Stop-Run 'the mod is not linked into the checkout.' }
        New-Item -ItemType Directory -Force (Join-Path $TgDir 'mods-external') | Out-Null
        New-Item -ItemType Junction -Path $link -Target $Repo | Out-Null
    }
    # a plain folder is a copy: it would build old code even while its mod.json is still the same
    if (-not ((Get-Item -Force -LiteralPath $link).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        Stop-Run "$link is a copy, not a link to this repository. Remove that folder and run again to link this one."
    }
    $a = (Get-FileHash (Join-Path $link 'mod.json')).Hash
    $b = (Get-FileHash (Join-Path $Repo 'mod.json')).Hash
    if ($a -ne $b) { Stop-Run "$link is not this repository (its mod.json differs). Remove it and run again to link this one." }
    Write-Ok "mods-external\$ModId is this repository"

    # adb: on PATH, or the SDK's platform-tools; tg also reads $env:ADB
    $adb = Get-Command adb -ErrorAction SilentlyContinue
    $adbPath = if ($adb) { $adb.Source } else { $null }
    if (-not $adbPath) {
        foreach ($sdk in @($env:ANDROID_HOME, $env:ANDROID_SDK_ROOT, (Join-Path $env:LOCALAPPDATA 'Android\Sdk'))) {
            if ($sdk -and (Test-Path (Join-Path $sdk 'platform-tools\adb.exe'))) { $adbPath = Join-Path $sdk 'platform-tools\adb.exe'; break }
        }
    }
    if (-not $adbPath) { Stop-Run 'adb not found: install the Android SDK platform-tools.' }
    $env:ADB = $adbPath
    $env:Path = (Split-Path -Parent $adbPath) + ';' + $env:Path
    Write-Ok "adb: $adbPath"
    return $adbPath
}

# ---- checks: the goggles -----------------------------------------------------------------------

# Waits until adb sees a ready device again (a stopped or started session can drop USB for a moment)
function Wait-Adb([string]$adbPath, [int]$seconds = 45) {
    $until = (Get-Date).AddSeconds($seconds)
    while ((Get-Date) -lt $until) {
        $ready = @(& $adbPath devices 2>&1 | ForEach-Object { "$_" } | Where-Object { $_ -match '^\S+\s+device$' })
        if ($ready.Count -eq 1) { return $true }
        Start-Sleep -Seconds 2
    }
    return $false
}

function Test-Goggles([string]$adbPath) {
    Write-Step 'The goggles'
    & $adbPath start-server 2>&1 | Out-Null
    $devs = @(& $adbPath devices 2>&1 | ForEach-Object { "$_" } | Where-Object { $_ -match '^\S+\s+(device|unauthorized|offline|no permissions|recovery|sideload)' })
    if ($devs.Count -eq 0) {
        # After a restart the goggles' ADB is off; tg adb turns it on through DJI's USB interface (DUML)
        Write-Warn 'adb sees no device: the goggles are not connected, or their ADB is off (it is after a restart).'
        if (-not (Confirm-Step 'Enable ADB on the goggles now (tg adb)?')) { Stop-Run 'no goggles over adb: connect them with a data cable, switched on, and run tg adb.' }
        $e = Invoke-Tg @('adb')
        if ($e.Code -ne 0) { Stop-Run 'tg adb failed (output above): check the cable and that the goggles are on.' }
        if (-not (Wait-Adb $adbPath)) { Stop-Run 'ADB was enabled but adb sees no device yet: unplug and plug in, then run the task again.' }
        $devs = @(& $adbPath devices 2>&1 | ForEach-Object { "$_" } | Where-Object { $_ -match '^\S+\s+(device|unauthorized|offline|no permissions|recovery|sideload)' })
    }
    $ready = @($devs | Where-Object { $_ -match '\sdevice$' })
    $other = @($devs | Where-Object { $_ -notmatch '\sdevice$' })
    foreach ($o in $other) { Write-Warn "adb: $o" }
    if ($ready.Count -eq 0) { Stop-Run 'the goggles are connected but adb cannot use them (see above): unplug and plug in again.' }
    if ($ready.Count -gt 1) { Stop-Run "more than one adb device is connected ($($ready.Count)): leave only the goggles connected." }
    Write-Ok 'adb sees one device'

    $d = Invoke-Tg @('doctor') -Quiet
    $rows = @{}
    foreach ($l in $d.Lines) {
        if ($l -match '^(ok|WARN|FAIL|fail|warn|error|ERROR)\s+(.+?)\s{2,}(.*)$') { $rows[$Matches[2].Trim()] = @($Matches[1], $Matches[3]) }
    }
    $need = @('node', 'dependencies', 'adb', 'ndk', 'goggles', 'firmware', 'tinkerglass')
    $info = @{}
    foreach ($n in $need) {
        $key = $rows.Keys | Where-Object { $_ -like "$n*" } | Select-Object -First 1
        if (-not $key) { Write-Host ($d.Lines -join "`n"); Stop-Run "tg doctor did not report '$n' (output above)." }
        $state, $value = $rows[$key]
        if ($state -ne 'ok') { Write-Host ($d.Lines -join "`n"); Stop-Run "tg doctor: $key is $state ($value)." }
        Write-Ok "$key  $value"
        $info[$n] = $value
    }
    if ($info.firmware -notmatch '\((zv\d+),\s*supported') { Stop-Run "the goggles' firmware is not supported: $($info.firmware)" }
    $platform = $Matches[1]
    $installed = if ($info.tinkerglass -match '^(\S+)') { $Matches[1] } else { '?' }

    return [pscustomobject]@{ Platform = $platform; Installed = $installed }
}

# Every review and install downloads each installed mod's release from GitHub again; without a
# token GitHub allows 60 requests an hour, and a 403 midway is what that looks like.
function Test-GitHub {
    Write-Step 'GitHub (the releases of your installed mods are downloaded again)'
    $m = Invoke-Tg @('mod', 'installed') -Quiet
    $repos = @($m.Lines | Where-Object { $_ -match 'https://github\.com/' }).Count
    $need = 4 * $repos + 2              # measured: a review reads 2 per mod, the install as many again
    try {
        $h = @{ 'User-Agent' = 'tinkerglass-mod-tasks' }
        if ($env:GITHUB_TOKEN) { $h['Authorization'] = "Bearer $env:GITHUB_TOKEN" }
        $rl = Invoke-RestMethod -Uri 'https://api.github.com/rate_limit' -Headers $h -TimeoutSec 15
        $left = [int]$rl.resources.core.remaining
        $reset = [DateTimeOffset]::FromUnixTimeSeconds([int64]$rl.resources.core.reset).LocalDateTime.ToString('HH:mm')
    } catch {
        Write-Warn "cannot reach api.github.com ($($_.Exception.Message)): the downloads may fail."
        if (-not (Confirm-Step 'Go on anyway?')) { Stop-Run 'GitHub unreachable.' }
        return
    }
    $who = if ($env:GITHUB_TOKEN) { 'with GITHUB_TOKEN' } else { 'without a token' }
    if ($left -lt $need) {
        Write-Warn "GitHub allows $left more requests $who until $reset; $repos installed mods need about $need."
        Write-Warn 'Wait until then, or set GITHUB_TOKEN (a fine-grained token, public repositories read-only).'
        if (-not (Confirm-Step 'Go on anyway?')) { Stop-Run 'GitHub request limit.' }
    } else { Write-Ok "$left GitHub requests left $who ($repos installed mods need about $need)" }
}

# The review's lines that take something away or change a mod's source are shown in color
function Show-Plan([string[]]$lines) {
    Write-Step 'The review'
    foreach ($l in $lines) {
        if ($l -match '^(remove|drop)\b') { Write-Host "  $l" -ForegroundColor Red }
        elseif ($l -match '^(keep)\b') { Write-Host "  $l" -ForegroundColor DarkGray }
        elseif ($l -match '^(add|update|replace)') { Write-Host "  $l" -ForegroundColor Green }
        elseif ($l -match '^(warning|boot start: STAYS ON)') { Write-Host "  $l" -ForegroundColor Yellow }
        else { Write-Host "  $l" }
    }
    $removed = @($lines | Where-Object { $_ -match '^(remove|drop)\b' })
    if ($removed.Count) { Write-Warn "$($removed.Count) mod(s) would be REMOVED (red above)." }
}

# ---- actions -----------------------------------------------------------------------------------

# The review asks nothing of the goggles; the install is checked against the installed set it read
function Invoke-Push($g) {
    Test-GitHub
    Write-Step "Review: install $ModId from this checkout (tg dev push --dry-run; builds it first)"
    $p = Invoke-Tg @('dev', 'push', $ModId, '--allow-untrusted', '--dry-run') -Quiet
    if ($p.Code -ne 0) { Write-Host $p.Text; Stop-Run 'the review failed (output above).' }
    Show-Plan $p.Lines
    if (-not ($p.Lines | Where-Object { $_ -match "^(add|update|replace)\S* ${ModId}: " })) {
        Stop-Run "the review does not put $ModId from this checkout on the goggles."
    }
    $plat = $p.Lines | Where-Object { $_ -match '^review: tinkerglass (\S+),' } | Select-Object -First 1
    if ($plat -and $plat -match '^review: tinkerglass (\S+),' -and $Matches[1] -ne $g.Installed) {
        Write-Warn "the goggles run tinkerglass $($g.Installed); this also installs tinkerglass $($Matches[1]) (tinkerglass main, checked above) with the mod."
    }
    $pushArgs = @('dev', 'push', $ModId, '--allow-untrusted', '--yes')
    if ($p.Lines | Where-Object { $_ -match '^boot start: STAYS ON' }) {
        Write-Host ''
        Write-Host 'Start at power-on is on, so this development build would start at every power-on.'
        if (Confirm-Step 'Turn start at power-on off first, so a restart brings back the stock goggles (tg boot on turns it on again)?') {
            $pushArgs += '--no-boot-start'
        }
    }
    Write-Host ''
    Write-Host 'This writes to /vendor and stays after a restart: tinkerglass has no temporary install any more.' -ForegroundColor Yellow
    Write-Host 'The "Goggles: Roll back" task swaps back to the version installed before.' -ForegroundColor Yellow
    if (-not (Confirm-Step 'Install it on the goggles now?')) { Write-Host 'Not installed; the goggles are unchanged.'; exit 0 }

    # Always with the mods stopped, so the new version starts fresh: a running session would switch
    # to it in place, and its tgd refuses a newer SDK ("switch: cannot load the installed version
    # (index SDK x, runtime SDK y)"), so the install timed out and rolled back.
    Write-Step 'Stop the mods (tg stop; the stock UI shows until the new version starts)'
    $s = Invoke-Tg @('stop')
    if ($s.Code -ne 0) { Stop-Run 'tg stop failed (output above); nothing was installed.' }
    # The USB link goes with the session it belongs to, so the install goes over ADB, once the
    # goggles answer there again (the USB mode may change back to the stock one first)
    Write-Step 'Wait for the goggles over ADB'
    $answered = $false
    $until = (Get-Date).AddSeconds(60)
    while (-not $answered -and (Get-Date) -lt $until) {
        if (Wait-Adb $env:ADB 10) { $answered = (Invoke-Tg @('status', '--adb') -Quiet).Code -eq 0 }
        if (-not $answered) { Start-Sleep -Seconds 2 }
    }
    if (-not $answered) { Stop-Run 'the goggles did not answer over ADB within 60 s after the mods stopped; nothing was installed (tg start brings the mods back).' }
    Write-Ok 'the goggles answer over ADB'
    $pushArgs += '--adb'
    Write-Step 'Install'
    $r = Invoke-Tg $pushArgs
    if ($r.Code -ne 0) { Stop-Run 'the install failed (output above).' }
    Write-Host ''
    Write-Host 'Done. Unplug USB to record (the SD card is the PC''s while connected), then run "Goggles: Logs".' -ForegroundColor Green
}

function Invoke-Rollback($g) {
    Write-Host 'Rolling back swaps the goggles to the tinkerglass version installed before this one, with its mods.'
    Write-Host 'It writes /vendor: keep the goggles powered and connected until it ends.'
    if (-not (Confirm-Step 'Roll back to the previous version now?')) { Write-Host 'Unchanged.'; exit 0 }
    Write-Step 'Roll back (tg rollback)'
    $r = Invoke-Tg @('rollback')
    if ($r.Code -ne 0) { Stop-Run 'the rollback failed (output above).' }
}

function Invoke-Install($g) {
    Test-GitHub

    $outDir = Join-Path $TgDir "out\install-$ModId"
    if (Test-Path $outDir) { Remove-Item -Recurse -Force $outDir }
    New-Item -ItemType Directory -Force $outDir | Out-Null

    Write-Step 'Build: the platform alone (tg dev build --core-only)'
    $b = Invoke-Tg @('dev', 'build', '--core-only', "--out=$outDir") -Quiet
    $core = Get-ChildItem $outDir -Filter 'tinkerglass-*.zip' | Sort-Object LastWriteTime | Select-Object -Last 1
    if ($b.Code -ne 0 -or -not $core) { Write-Host $b.Text; Stop-Run 'the platform build failed (output above).' }
    Write-Ok $core.Name
    if ($core.Name -notmatch [regex]::Escape($g.Installed)) {
        Write-Warn "the goggles run tinkerglass $($g.Installed), this checkout builds $($core.BaseName -replace '^tinkerglass-', ''):"
        Write-Warn 'installing would also change the platform. Check out the matching commit if that is not what you want.'
    }

    Write-Step "Build: the mod's release ZIP (tg dev pack --platform=$($g.Platform))"
    $k = Invoke-Tg @('dev', 'pack', "--dir=$Repo", "--platform=$($g.Platform)") -Quiet
    $zip = $k.Lines | Where-Object { $_ -match '\.zip\s*$' } | Select-Object -Last 1
    if ($k.Code -ne 0 -or -not $zip) { Write-Host $k.Text; Stop-Run "packing the mod failed (output above). Is $($g.Platform) in mod.json's platforms?" }
    $zip = $zip.Trim()
    if (-not [IO.Path]::IsPathRooted($zip)) { $zip = Join-Path $TgDir $zip }
    $modZip = Join-Path $outDir (Split-Path -Leaf $zip)
    Copy-Item $zip $modZip -Force
    Write-Ok (Split-Path -Leaf $modZip)

    Write-Step 'Review (tg install --dry-run)'
    $planArgs = @('install', '--bundle=' + $core.FullName, '--allow-untrusted', $modZip)
    $p = Invoke-Tg ($planArgs + @('--dry-run')) -Quiet
    if ($p.Code -ne 0) { Write-Host $p.Text; Stop-Run 'the review failed (output above).' }
    Show-Plan $p.Lines

    Write-Host ''
    Write-Host 'This writes to /vendor and survives restarts. Keep the goggles powered and connected until it says healthy;' -ForegroundColor Yellow
    Write-Host 'tinkerglass checks the new install and goes back to the previous one if it is not healthy.' -ForegroundColor Yellow
    if (-not (Confirm-Step 'Install this on the goggles now?')) { Write-Host 'Not installed; /vendor is unchanged.'; exit 0 }

    Write-Step 'Install (tg install)'
    $r = Invoke-Tg ($planArgs + @('--yes'))
    if ($r.Code -ne 0) { Stop-Run 'the install failed (output above).' }
}

# ---- main --------------------------------------------------------------------------------------

$TgDir = Find-Checkout
Push-Location $TgDir
try {
    $adbPath = Test-Pc
    if ($Action -eq 'StopAdb') { exit 0 }    # the finally below stops it
    if ($Action -eq 'Logs') {
        Write-Step "Log of $ModId (Ctrl+C ends it)"
        & node (Join-Path $TgDir 'bin\tg.js') logs -f "--mod=$ModId"
        exit $LASTEXITCODE
    }
    if ($Action -in @('Push', 'Install')) { Test-Platform }
    $g = Test-Goggles $adbPath
    switch ($Action) {
        'Push' { Invoke-Push $g }
        'Install' { Invoke-Install $g }
        'Rollback' { Invoke-Rollback $g }
    }
} finally {
    # The adb server holds the goggles' USB interface, and while it runs the tinkerglass web app
    # (WebUSB) cannot connect: stop it whatever way the task ends (done, No, an error, Ctrl+C).
    if ($env:ADB -and (Test-Path $env:ADB)) {
        & $env:ADB kill-server 2>&1 | Out-Null
        Write-Host ''
        Write-Host 'adb stopped: the tinkerglass web app can connect to the goggles now.' -ForegroundColor DarkGray
    }
    Pop-Location
}
