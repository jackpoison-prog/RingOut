# Ring Out - Ver 1.0 : first-time setup (Windows)
#
# Builds your personal copy from a GameCube disc image you already have. Nothing
# game-derived ships with this package -- this script extracts the disc and
# recompiles its executable here, on your machine.
#
# Usage:  .\setup.ps1 C:\path\to\your\disc.iso [-Spawn C:\path\to\xbox.iso] [-Heihachi C:\path\to\ps2.iso] [-AddToSteam | -NoSteam]
#         .\setup.ps1 -Spawn C:\path\to\xbox.iso      (add a guest to the install already here)
#
#   -Spawn       also build Spawn from your Xbox Soul Calibur II disc image
#   -Heihachi    also build Heihachi from your PS2 Soul Calibur II disc image
#                (US GameCube disc only; see SPAWN and HEIHACHI in README.txt)
#   -AddToSteam  add Ring Out to Steam at the end without asking (closing and
#                restarting Steam if it is running). -NoSteam: do not offer it.
#   -CheckOnly   check ONE disc image (the GameCube one, or -Spawn, or -Heihachi) and
#                stop; nothing is built or changed. The launcher runs this right after
#                each pick. Exit 0 usable, 2 usable but MAY NOT WORK (an executable
#                RingOut does not know), anything else refused. -CheckReport <file>
#                receives the message to show.
#
# Unlike the Linux build, the toolchain is bundled: toolchain\ carries clang,
# lld, cmake and ninja, so there is nothing for you to install.

[CmdletBinding()]
param([Parameter(Position = 0)][string]$Iso, [string]$Spawn, [string]$Heihachi, [switch]$AddToSteam, [switch]$NoSteam,
      [switch]$CheckOnly, [string]$CheckReport)

$ErrorActionPreference = 'Stop'
$Here  = Split-Path -Parent $MyInvocation.MyCommand.Path
$Deps  = Join-Path $Here 'module-src\deps'
$Tools = Join-Path $Here 'toolchain'

function Die($msg) { Write-Host $msg -ForegroundColor Red; exit 1 }

# Test-GcImage <path> -> $null when the GameCube image can be read, else the message to show.
# Check the image BEFORE the long extract, and say something useful. dolrecomp
# accepts only .iso and .wbfs, and wants a plain uncompressed image: it reads
# the GameCube magic C2 33 9F 3D at offset 0x1C. A compressed image (NKit, RVZ
# renamed to .iso) passes the extension test and then fails with a message that
# does not explain what to do about it.
function Test-GcImage([string]$Path) {
$ext = [System.IO.Path]::GetExtension($Path).ToLowerInvariant()
if ($ext -notin '.iso', '.wbfs') {
    return @"
'$ext' images cannot be read directly -- only .iso and .wbfs are supported.

Convert it to a plain ISO first. In Dolphin: right-click the game ->
Properties -> Convert File, choose format "ISO" with no compression.
"@
}
if ($ext -eq '.iso') {
    $fs = [System.IO.File]::OpenRead($Path)
    try {
        $hdr = New-Object byte[] 32
        $null = $fs.Read($hdr, 0, 32)
    } finally { $fs.Dispose() }
    # Big-endian 0xC2339F3D at 0x1C.
    if (-not ($hdr[0x1C] -eq 0xC2 -and $hdr[0x1D] -eq 0x33 -and
              $hdr[0x1E] -eq 0x9F -and $hdr[0x1F] -eq 0x3D)) {
        $id = -join ($hdr[0..5] | ForEach-Object { if ($_ -ge 32 -and $_ -lt 127) { [char]$_ } else { '.' } })
        $sizeMB = [int]((Get-Item -LiteralPath $Path).Length / 1MB)
        # A GameCube disc holds at most ~1.36 GB. Anything materially larger is
        # a DVD -- the PS2 or Xbox release of the same game, which people pick
        # by mistake because the filename looks right. Telling them to
        # "decompress it in Dolphin" would be useless advice for that case.
        if ($sizeMB -gt 1500) {
            return @"
That image is $sizeMB MB, which is too large to be a GameCube disc (max ~1400 MB).

It is almost certainly the PlayStation 2 or Xbox release of the game. Those
are the same game but a completely different console, and this port recompiles
GameCube PowerPC code specifically -- it cannot use them.

  disc id read: '$id'

You need the GameCube version, around 1.0-1.4 GB, whose first six bytes are a
disc id like GRSEAF.
"@
        }
        return @"
That .iso is not a plain GameCube disc image.

The GameCube signature is missing from its header, which usually means the file
is compressed -- an NKit image, or an RVZ/GCZ renamed to .iso. It has to be
decompressed before it can be recompiled.

  disc id read: '$id'
  size:         $sizeMB MB

In Dolphin: right-click the game -> Properties -> Convert File, choose
format "ISO" and compression "None".
"@
    }
}
return $null
}

# The guests, from the player's own Xbox and PS2 disc images, as setup.sh: tools\guests\setup_guests.py
# does the work and every check, and never touches the install unless the new archive is complete.
#   Invoke-Guests <xbox image or ""> <ps2 image or ""> [-CheckImage] -> the driver's status
#   (0 built or usable, 1 failed, 3 refused)
function Invoke-Guests([string]$SpawnImage, [string]$HeihachiImage, [switch]$CheckImage) {
    $driver = if ($env:RINGOUT_GUESTS_DRIVER) { $env:RINGOUT_GUESTS_DRIVER } else { Join-Path $Here 'tools\guests\setup_guests.py' }
    New-Item -ItemType Directory -Force -Path (Join-Path $Here 'work') | Out-Null
    $guestArgs = @($driver)
    if ($SpawnImage)    { $guestArgs += @('--spawn', $SpawnImage) }
    if ($HeihachiImage) { $guestArgs += @('--heihachi', $HeihachiImage) }
    $guestArgs += @('--game', (Join-Path $Here 'game'), '--log', (Join-Path $Here 'work\guests.log'))
    if ($CheckImage) { $guestArgs += '--check-image' }
    # CC: the sound encoder is compiled with the bundled clang, which is not on PATH.
    # PYTHONUTF8: a path the console code page cannot write must not fail the build.
    $oldCC = $env:CC; $oldUtf8 = $env:PYTHONUTF8
    $env:CC = $Clang; $env:PYTHONUTF8 = '1'
    try {
        & $Python @guestArgs | ForEach-Object { Write-Host "    $_" }
        return $LASTEXITCODE
    } finally {
        $env:CC = $oldCC; $env:PYTHONUTF8 = $oldUtf8
    }
}
# After a refusal or a failure: carry on without the guests (the default, and what a run with nobody to
# answer does) or stop. -> $true to carry on.
function Confirm-WithoutGuests {
    if ([Console]::IsInputRedirected) {
        Write-Host "    continuing without the guest fighters"
        return $true
    }
    $answer = Read-Host "  The guest fighters could not be built: continue without them? [Y/n]"
    return ($answer -notmatch '^[Nn]')
}
# Whether the installed module was generated with the guests' code sites, as setup.sh: gate group 1
# (bit 2 of DOLRECOMP_GATE_GROUPS in generated.h) and, for Heihachi, group 2 (bit 4).
function Test-ModuleHasGuestSites([bool]$NeedHeihachi) {
    $gen = Join-Path $Here 'work\out\generated\generated.h'
    if (-not (Test-Path -LiteralPath $gen)) { return $false }
    $line = Select-String -LiteralPath $gen -Pattern '^#define DOLRECOMP_GATE_GROUPS (0x[0-9A-Fa-f]+)u\s*$' | Select-Object -First 1
    if (-not $line) { return $false }
    $groups = [Convert]::ToInt32($line.Matches[0].Groups[1].Value, 16)
    $need = if ($NeedHeihachi) { 6 } else { 2 }
    return (($groups -band $need) -eq $need)
}

foreach ($image in @(@('Spawn', $Spawn), @('Heihachi', $Heihachi))) {
    if ($image[1] -and -not (Test-Path -LiteralPath $image[1] -PathType Leaf)) {
        Write-Host "-$($image[0]): no such file: $($image[1])" -ForegroundColor Red
        exit 1
    }
}
if ($Spawn)    { $Spawn    = (Resolve-Path -LiteralPath $Spawn).Path }
if ($Heihachi) { $Heihachi = (Resolve-Path -LiteralPath $Heihachi).Path }
$GuestsOnly = [bool](-not $Iso -and ($Spawn -or $Heihachi))

if (-not $GuestsOnly -and (-not $Iso -or -not (Test-Path -LiteralPath $Iso -PathType Leaf))) {
    Write-Host "Usage: .\setup.ps1 C:\path\to\your\disc.iso [-Spawn C:\path\to\xbox.iso] [-Heihachi C:\path\to\ps2.iso]"
    Write-Host ""
    Write-Host "Supply a GameCube disc image you already have."
    Write-Host "  -Spawn     also build Spawn from your Xbox Soul Calibur II disc image"
    Write-Host "  -Heihachi  also build Heihachi from your PS2 Soul Calibur II disc image"
    exit 1
}
if ($Iso) { $Iso = (Resolve-Path -LiteralPath $Iso).Path }

# --- toolchain ------------------------------------------------------------
# Prefer the bundled toolchain; fall back to anything already on PATH so a
# developer with their own LLVM is not forced to use ours.
function Find-Tool($name) {
    $bundled = Join-Path $Tools "bin\$name.exe"
    if (Test-Path -LiteralPath $bundled) { return $bundled }
    $onPath = Get-Command "$name.exe" -ErrorAction SilentlyContinue
    if ($onPath) { return $onPath.Source }
    return $null
}

$Clang = Find-Tool 'clang'
$Cmake = Find-Tool 'cmake'
$Ninja = Find-Tool 'ninja'

# The module's CMake does find_package(Python3 REQUIRED) for gen_module_tables.py.
# The bundled interpreter is the embeddable build, which is deliberately not on
# PATH and not in the registry, so CMake will never discover it on its own --
# it has to be pointed at explicitly.
$Python = Join-Path $Tools 'python\python.exe'
if (-not (Test-Path -LiteralPath $Python)) {
    $onPath = Get-Command 'python.exe' -ErrorAction SilentlyContinue
    $Python = if ($onPath) { $onPath.Source } else { $null }
}

# -CheckOnly: one image, checked now, so a wrong disc is found when it is picked rather than minutes
# into the build. The guest check is setup_guests.py --check-image, the same one the build runs.
if ($CheckOnly) {
    $msg = ''; $rc = 0
    if ($Spawn -or $Heihachi) {
        if (-not $Python) {
            $msg = 'The bundled Python is missing from toolchain\. Extract the release again.'; $rc = 1
        } else {
            $driver = Join-Path $Here 'tools\guests\setup_guests.py'
            $kind = if ($Spawn) { '--spawn' } else { '--heihachi' }
            $image = if ($Spawn) { $Spawn } else { $Heihachi }
            New-Item -ItemType Directory -Force -Path (Join-Path $Here 'work') | Out-Null
            # Continue: Windows PowerShell turns a native program's stderr into errors, and 'Stop'
            # would end the script on the first line the driver prints there.
            $oldPref = $ErrorActionPreference; $oldUtf8 = $env:PYTHONUTF8
            $ErrorActionPreference = 'Continue'; $env:PYTHONUTF8 = '1'
            try {
                $msg = (& $Python $driver $kind $image --game (Join-Path $Here 'game') `
                        --log (Join-Path $Here 'work\check.log') --check-image 2>&1 |
                        ForEach-Object { "$_" }) -join "`n"
                $rc = $LASTEXITCODE
            } finally { $ErrorActionPreference = $oldPref; $env:PYTHONUTF8 = $oldUtf8 }
            # 2 is reserved for MAY NOT WORK; Python itself exits 2 when it cannot run the driver.
            if ($rc -eq 2) { $rc = 1 }
            if ($rc -eq 0 -and $msg -match 'MAY NOT WORK') { $rc = 2 }
        }
    } else {
        $msg = Test-GcImage $Iso
        if ($msg) { $rc = 3 } else { $msg = '' }
        # The picker takes the US disc only, as the Linux AppImage does: its first six bytes are
        # the disc ID. (A disc given on the command line still builds as before.)
        if ($rc -eq 0 -and [System.IO.Path]::GetExtension($Iso).ToLowerInvariant() -in '.iso', '.gcm') {
            $fs = [System.IO.File]::OpenRead($Iso)
            try { $hdr = New-Object byte[] 6; $null = $fs.Read($hdr, 0, 6) } finally { $fs.Dispose() }
            $id = -join ($hdr | ForEach-Object { if (($_ -ge 48 -and $_ -le 57) -or ($_ -ge 65 -and $_ -le 90) -or ($_ -ge 97 -and $_ -le 122)) { [char]$_ } else { '?' } })
            if ($id -cne 'GRSEAF') {
                $msg = "This is not the US GameCube disc (found $id). RingOut needs GRSEAF."; $rc = 3
            }
        }
    }
    if ($CheckReport) { [System.IO.File]::WriteAllText($CheckReport, $msg.Trim(), (New-Object System.Text.UTF8Encoding $false)) }
    else { Write-Host $msg }
    exit $rc
}

$missing = @()
if (-not $Clang)  { $missing += 'clang' }
if (-not $Cmake)  { $missing += 'cmake' }
if (-not $Ninja)  { $missing += 'ninja' }
if (-not $Python) { $missing += 'python' }
if ($missing.Count -gt 0) {
    Die ("Bundled toolchain is incomplete -- missing: {0}`nExpected it under {1}`nRe-download the release; the toolchain\ folder must be extracted with everything else." -f ($missing -join ', '), $Tools)
}

# A compiler being PRESENT is not the same as a compiler that WORKS. The Linux
# build learned this the hard way on SteamOS (clang present, libc headers
# absent, failure only after several minutes of extracting and recompiling).
# Compile something trivial FIRST -- an unpacked-wrong or AV-quarantined
# toolchain fails here in a second instead of ten minutes in.
$probe = Join-Path ([System.IO.Path]::GetTempPath()) ("ringout-probe-" + [guid]::NewGuid())
New-Item -ItemType Directory -Force -Path $probe | Out-Null
try {
    $probeSrc = Join-Path $probe 'probe.c'
    @'
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
int main(void) { return (int)strlen(""); }
'@ | Set-Content -LiteralPath $probeSrc -Encoding ASCII

    & $Clang $probeSrc -o (Join-Path $probe 'probe.exe') 2>&1 | Out-Null
    if ($LASTEXITCODE -ne 0) {
        Die @"
The bundled C compiler cannot compile a trivial program.

Most likely causes:
  1. Antivirus quarantined part of toolchain\ -- clang and lld are frequently
     false-positived. Check your AV quarantine and restore/exclude this folder.
  2. The zip was extracted with a tool that dropped or truncated files. Extract
     again with Windows Explorer or 7-Zip.
"@
    }
} finally {
    Remove-Item -Recurse -Force -LiteralPath $probe -ErrorAction SilentlyContinue
}
Write-Host "Using C compiler: $Clang"

# -Spawn or -Heihachi with no GameCube disc: only them, into the install already here. Nothing else
# runs in this mode, so a refusal or a failure is the result, and the exit status says so.
if ($GuestsOnly) {
    if (-not (Test-Path -LiteralPath (Join-Path $Here 'game\files\root.olk'))) {
        Die "Guest-only setup needs an existing install: give your GameCube disc image too."
    }
    if (-not (Test-ModuleHasGuestSites ([bool]$Heihachi))) {
        Die @"
Adding guest fighters rebuilds the game with their code sites, which needs your GameCube disc:
  .\setup.ps1 <your GameCube disc image> -Spawn <your Xbox disc image> -Heihachi <your PS2 disc image>
  (either guest on its own works too)
"@
    }
    Write-Host "==> Guest fighters"
    $rc = Invoke-Guests $Spawn $Heihachi
    if ($rc -ne 0) { Write-Host "  Nothing was changed." }
    exit $rc
}

# A guest image that cannot be used is found now, before the long build, not after it. One image at a
# time: a refused Xbox disc must not take a good PS2 disc's Heihachi with it.
if ($Spawn -or $Heihachi) {
    Write-Host "==> Guest fighters: checking the disc images"
    if ($Spawn -and (Invoke-Guests $Spawn '' -CheckImage) -ne 0) {
        if (-not (Confirm-WithoutGuests)) { Write-Host "  Stopped. Nothing was changed."; exit 1 }
        $Spawn = ''
    }
    if ($Heihachi -and (Invoke-Guests '' $Heihachi -CheckImage) -ne 0) {
        if (-not (Confirm-WithoutGuests)) { Write-Host "  Stopped. Nothing was changed."; exit 1 }
        $Heihachi = ''
    }
}

# --- 1/3 extract ----------------------------------------------------------
$bad = Test-GcImage $Iso
if ($bad) { Die $bad }


Write-Host "==> 1/3  Extracting disc"
$Game = Join-Path $Here 'game'
if (Test-Path -LiteralPath $Game) { Remove-Item -Recurse -Force -LiteralPath $Game }
# 2>&1 so dolrecomp's stderr lands in this window; it explains the failure and
# was previously invisible to anyone reporting a problem.
& (Join-Path $Here 'tools\dolrecomp.exe') extract $Iso $Game 2>&1 | Write-Host
if ($LASTEXITCODE -ne 0) { Die "Disc extraction failed (dolrecomp exit $LASTEXITCODE). See the messages above." }

$bootBin = Join-Path $Game 'sys\boot.bin'
if (-not (Test-Path -LiteralPath $bootBin)) { Die "Could not read a disc ID -- is that a GameCube disc image?" }
$idBytes = [System.IO.File]::ReadAllBytes($bootBin)[0..5]
$DiscId  = -join ($idBytes | ForEach-Object { [char]$_ })
if ($DiscId -notmatch '^[A-Za-z0-9]{6}$') { Die "Could not read a disc ID -- is that a GameCube disc image?" }
Write-Host "    disc id: $DiscId"

# --- 2/3 recompile --------------------------------------------------------
Write-Host "==> 2/3  Recompiling the game executable (several minutes)"
$Work = Join-Path $Here 'work'
if (Test-Path -LiteralPath $Work) { Remove-Item -Recurse -Force -LiteralPath $Work }
New-Item -ItemType Directory -Force -Path $Work | Out-Null

$jobs = [Environment]::ProcessorCount
# --idle-pc is NOT optional, and this script omitted it until 1.6.1 (RingOut#12).
# Loop back-edges compile to native gotos, which is where much of the speed comes
# from -- but the game's idle spin loop must stay a dispatcher return, or the
# host never sees the game idling and idle-skip silently stops working. Without
# the flag the recompiler does NOT detect it: the loop becomes a native goto and
# the CPU thread spins at full load, which is exactly "one core pegged, well
# under 60". "auto" finds the loop in THIS disc (0x80185DEC US, 0x8017F35C JP,
# 0x8018D544 PAL) and prints it; setup.sh has passed it since 2026-08-25.
# --leader-cases: switch cases only where control can arrive, not one per
# instruction (identical game state; -8.96% CPU cycles with its retrained
# profile). EVERY KNOWN DISC, exactly as setup.sh: the flag changes every chunk's
# control flow, so a disc gets it only once its own profile has been retrained
# with it. All three have been, each gated on identical frame hashes over 16000
# frames first: JP -20.00% cycles, PAL -21.32%, Plus -20.73%, against what
# those players get today. An unknown disc ID still gets none of this.
$LeaderCases = @()
if ('GRSEAF', 'GRSJAF', 'GRSPAF', 'GRSEPS' -contains $DiscId) { $LeaderCases = @('--leader-cases') }
if ('GRSEAF', 'GRSEPS' -contains $DiscId) {
    # --direct-calls, exactly as setup.sh: cross-chunk calls stay native (-22.6%
    # CPU cycles with its profile). It changes guest timing slightly, so replays
    # carry a timing marker. Every PC the run loop hooks (the movie player's)
    # must still go through the dispatcher, so each is passed as --dispatch-pc.
    # US and Plus take this list: Plus is a hack of the US text, so its movie
    # library is byte-identical at all six of these addresses, and it was
    # playtested on this build. JP is playtested too but needs none of them
    # (see below). PAL is measured and gated but awaits a playtest.
    $LeaderCases = @('--leader-cases', '--direct-calls',
        '--dispatch-pc', '0x8020C1E8', '--dispatch-pc', '0x80209138', '--dispatch-pc', '0x8020D3B8',
        '--dispatch-pc', '0x80207E90', '--dispatch-pc', '0x80207EE8', '--dispatch-pc', '0x80208244',
        # The game's render-list layer and item functions, hooked under a wide
        # screen shape (StaticRecompRenderLayerHook.h); gated, as setup.sh.
        '--gated-pc', '0x80020348', '--gated-pc', '0x8001F804',
        # The game's screen setter and menu page setter, gate group 3: the in-game Video Settings
        # pages. Gated, not --dispatch-pc: dispatch points cost +18.5% cycles in gameplay.
        '--gated-pc', '0x801325E0@3', '--gated-pc', '0x80133D44@3',
        # MODE SELECT's set-up and input block, gate group 3 too: EXIT GAME.
        '--gated-pc', '0x80128FF4@3', '--gated-pc', '0x80129D38@3',
        # --self-calls, as setup.sh: a call within the same chunk is native too
        # (-5.8% CPU cycles on top, with its own retrained profile).
        '--self-calls')
}
elseif ($DiscId -eq 'GRSPAF') {
    # PAL, playtested, with its OWN six: the movie library sits +0x7750 from the
    # US one (mapped by .github/scripts/map-fmv-hooks.py, all six agreeing on
    # that delta). The runtime's per-disc table (StaticRecompFmvHooks.h) hooks
    # these same six, which needs them to stay dispatch points; it is also what
    # the playtested build was built with.
    $LeaderCases = @('--leader-cases', '--direct-calls',
        '--dispatch-pc', '0x80213938', '--dispatch-pc', '0x80210888', '--dispatch-pc', '0x80214B08',
        '--dispatch-pc', '0x8020F5E0', '--dispatch-pc', '0x8020F638', '--dispatch-pc', '0x8020F994',
        '--gated-pc', '0x8002051C', '--gated-pc', '0x8001F9D8',
        '--self-calls')
}
elseif ($DiscId -eq 'GRSJAF') {
    # JP, playtested too, but with NO --dispatch-pc and that is deliberate: its
    # movie library is not mapped, so the run loop hooks nothing on this disc
    # (no row in the per-disc table), and the US addresses are not entry points
    # here at all (0 entry-switch cases, absent from generated_entries.txt).
    # The idle PC protects itself.
    $LeaderCases = @('--leader-cases', '--direct-calls', '--self-calls')
}
# The guests' code sites and hooks, exactly as setup.sh (see there for what each is): gate group 1 is
# Spawn's nine, group 2 Heihachi's six. ONLY WITH -Spawn OR -Heihachi, and all of them for either guest
# (one module and one profile for any guest build): the gates cost every player cycles, so a build
# without a guest is the ungated one. US disc only.
if (($Spawn -or $Heihachi) -and $DiscId -eq 'GRSEAF') {
    $LeaderCases += @(
        '--gated-pc', '0x800834DC@1', '--gated-pc', '0x80083594@1', '--gated-pc', '0x800B5628@1',
        '--gated-pc', '0x80091494@1', '--gated-pc', '0x8011D444@1', '--gated-pc', '0x8011DBE8@1',
        '--gated-pc', '0x8011D574@1', '--gated-pc', '0x80178BD4@1', '--gated-pc', '0x80178C50@1',
        '--gated-pc', '0x80032E44@2', '--gated-pc', '0x8015196C@2', '--gated-pc', '0x80151C44@2',
        '--gated-pc', '0x80153244@2', '--gated-pc', '0x801530A4@2', '--gated-pc', '0x801521B8@2')
}
# Chunk overhang, as in setup.sh: US, Plus and PAL only (one chunk boundary on
# those three falls inside a hot loop); not JP, whose layout does not straddle.
if ($DiscId -in @('GRSEAF', 'GRSEPS', 'GRSPAF')) { $LeaderCases += @('--chunk-overhang', '512') }
# RAM bases, as in setup.sh: stores based on r1, r2 or r13 (stack pointer and the
# small-data bases) skip the RAM/MMIO range test. All four discs.
if ($DiscId -in @('GRSEAF', 'GRSEPS', 'GRSJAF', 'GRSPAF')) { $LeaderCases += @('--ram-bases', '1,2,13') }
# One MSR.FP test per straight-line run of FP instructions, as in setup.sh. All four discs.
if ($DiscId -in @('GRSEAF', 'GRSEPS', 'GRSJAF', 'GRSPAF')) { $LeaderCases += @('--fp-check-once') }
# --native-skin (all four discs): the CPU skinning loops run as native C (see setup.sh for the numbers);
# frame hashes are identical on all four discs.
if ($DiscId -in @('GRSEAF', 'GRSEPS', 'GRSJAF', 'GRSPAF')) { $LeaderCases += @('--native-skin') }
# --native-regions, as in setup.sh: the disc's hottest loops and functions run as native C. The list ships
# beside the profile; a disc without one builds as before.
$RegionList = Join-Path $Here "module-src\profiles\$DiscId.regions"
if (Test-Path $RegionList) { $LeaderCases += @('--native-regions', $RegionList) }
# Fewer returns to the dispatcher, as in setup.sh (all four discs): function overhang, loop budget 4000,
# jump tables, indirect calls; --dynamic-loop-budget lets a loop run on to the next timing event.
if ($DiscId -in @('GRSEAF', 'GRSJAF', 'GRSEPS', 'GRSPAF')) { $LeaderCases += @('--function-overhang', '4096', '--loop-budget', '4000', '--dynamic-loop-budget', '--jump-tables', '--indirect-calls') }
# All four discs, as in setup.sh: leaf functions inlined at native call sites, two-lane vectors in the skin
# loops, direct paired-single loads and stores in the native regions.
if ($DiscId -in @('GRSEAF', 'GRSJAF', 'GRSEPS', 'GRSPAF')) { $LeaderCases += @('--inline-leaves', '32', '--skin-simd', '--region-psq') }
# US, JP and Plus (not PAL: no gain there), as in setup.sh: two-lane paired-single vectors in the native regions,
# and a native region keeps an indirect call native instead of exiting there.
if ($DiscId -in @('GRSEAF', 'GRSJAF', 'GRSEPS')) { $LeaderCases += @('--region-simd', '--region-indirect-calls') }
# Twin chunks, as in setup.sh: a fast copy of each chunk entered only at the
# entry PCs a training run used (the list ships beside the profile), the
# ordinary chunk as a cold fallback. A disc without a list builds as before.
$Twin = @()
$HotList = Join-Path $Here "module-src\profiles\$DiscId.hot"
# --twin-cr as in setup.sh: CR fields in write-through locals in the fast copy.
if (Test-Path $HotList) { $Twin = @('--twin-hot', $HotList, '--twin-regs', 'ratio', '--twin-cr') }
& (Join-Path $Here 'tools\dolrecomp.exe') --gamecube (Join-Path $Game 'sys\main.dol') --idle-pc auto @LeaderCases @Twin "-j$jobs" (Join-Path $Work 'out')
if ($LASTEXITCODE -ne 0) { Die "Recompilation failed." }

# gen_module_tables.py reads main.dol from alongside the generated sources.
Copy-Item (Join-Path $Game 'sys\main.dol') (Join-Path $Work 'out\generated\main.dol')

# --- 3/3 build the module -------------------------------------------------
# ZIP stores DOS timestamps with no timezone, so files written by CI at 21:49
# UTC extract as 21:49 LOCAL. Anyone west of UTC therefore ends up with build
# inputs dated in the future, and ninja can never make build.ninja newer than
# CMakeLists.txt:
#
#   ninja: error: manifest 'build.ninja' still dirty after 100 tries,
#                 perhaps system time is not set
#
# The clock is fine; the files are ahead of it. Pull anything future-dated back
# to now before configuring.
$now = Get-Date
$future = @(Get-ChildItem (Join-Path $Here 'module-src') -Recurse -File -ErrorAction SilentlyContinue |
           Where-Object { $_.LastWriteTime -gt $now })
if ($future.Count -gt 0) {
    Write-Host "    normalising $($future.Count) future-dated file(s) from the archive"
    foreach ($f in $future) { try { $f.LastWriteTime = $now } catch { } }
}

Write-Host "==> 3/3  Building the module"
# PROFILE-GUIDED BUILD, PICKED BY DISC ID -- the same choice setup.sh makes, and
# another thing this script never did until 1.6.1 (RingOut#12). The profiles and
# llvm-profdata have shipped in this package all along; nothing passed them in,
# and the module's CMake builds unprofiled unless MODULE_PGO_PROFILE is set.
# Worth 10-14% of CPU time on a real match.
#
# A profile only fits the disc it was trained on (chunk functions are named by
# guest address), and a MISMATCHED one is worse than none -- so this disc's
# profile or nothing. SC2 Plus hooks the US executable in place, so its chunks
# are the US disc's and it takes the US profile. The CMakeLists still probes the
# file with this clang and builds normally if it cannot use it.
# Not $Profile: PowerShell variables are case-insensitive, and $PROFILE is an
# automatic variable holding the user's profile-script path.
$Profiles = Join-Path $Here 'module-src\profiles'
$PgoProfile = Join-Path $Profiles "$DiscId.profdata"
if (-not (Test-Path -LiteralPath $PgoProfile) -and $DiscId -eq 'GRSEPS') {
    $PgoProfile = Join-Path $Profiles 'GRSEAF.profdata'
}
# A guest build has their gated PCs, which change chunks' control flow: it takes the profile trained
# with them, as setup.sh. Without one it keeps the ordinary profile (the CMakeLists drops what does not fit).
$GuestProfile = Join-Path $Profiles "$DiscId.guests.profdata"
if (($Spawn -or $Heihachi) -and (Test-Path -LiteralPath $GuestProfile)) { $PgoProfile = $GuestProfile }
$PgoArgs = @()
if (Test-Path -LiteralPath $PgoProfile) {
    $PgoArgs = @("-DMODULE_PGO_PROFILE=$PgoProfile")
    Write-Host "    profile-guided build for $DiscId (this takes longer, and is worth it)"
} else {
    Write-Host "    no profile ships for $DiscId, so this builds without one."
    Write-Host "    Your module is correct; a profiled build is 10-14% faster."
}

# Inline paired-single fast path: every known disc, same gate as --leader-cases
# -- it changes chunk control flow, so a disc needs a profile trained with it,
# and all four now have one.
# MODULE_MEM_FAST, as setup.sh: leaner inlined RAM accesses (-6.3% CPU cycles
# with its retrained profile; the game's behaviour is unchanged).
$PsqFast = @()
if ('GRSEAF', 'GRSJAF', 'GRSPAF', 'GRSEPS' -contains $DiscId) {
    $PsqFast = @('-DMODULE_PSQ_FAST=ON', '-DMODULE_MEM_FAST=ON')
}

& $Cmake -S (Join-Path $Here 'module-src') -B (Join-Path $Work 'build') -GNinja `
    "-DCMAKE_MAKE_PROGRAM=$Ninja" `
    -DCMAKE_BUILD_TYPE=Release `
    "-DCMAKE_C_COMPILER=$Clang" `
    "-DPython3_EXECUTABLE=$Python" `
    -DCMAKE_C_FLAGS="-march=native" `
    @PgoArgs `
    @PsqFast `
    "-DGAME_ID=$DiscId" `
    "-DGENERATED_DIR=$(Join-Path $Work 'out\generated')" `
    "-DDOLRECOMP_SRC=$(Join-Path $Deps 'dolrecomp-src')" `
    "-DGXRUNTIME_INC=$(Join-Path $Deps 'gxruntime-include')" `
    "-DCHASSIS_ABI_DIR=$(Join-Path $Deps 'chassis-abi')" `
    "-DMODULE_TEMPLATE=$(Join-Path $Deps 'module-template')"
if ($LASTEXITCODE -ne 0) { Die "Module configure failed." }

& $Cmake --build (Join-Path $Work 'build')
if ($LASTEXITCODE -ne 0) { Die "Module build failed." }

$dll = Join-Path $Work "build\g${DiscId}_recomp.dll"
if (-not (Test-Path -LiteralPath $dll)) { Die "Module built but g${DiscId}_recomp.dll was not produced." }
Copy-Item $dll (Join-Path $Here 'bin') -Force

# The guests, now that the game data they are built against is in place (stage 1 starts from an empty game\).
if ($Spawn -or $Heihachi) {
    Write-Host "==> Guest fighters (a few minutes)"
    if ((Invoke-Guests $Spawn $Heihachi) -ne 0 -and -not (Confirm-WithoutGuests)) {
        Write-Host "  Stopped. The game itself is installed; run RingOut.exe to play."
        exit 1
    }
}

# The game's own artwork, taken from the disc you supplied -- the same step
# setup.sh runs on Linux, and the same rule: NONE of it ships in this package.
# It belongs to the publisher, so it is extracted here on your machine exactly
# as the module above is. gc-art.py is standard library only, so the bundled
# Python runs it with nothing installed.
#
# art\icon.ico is what the shortcuts point at, preferring the memory-card icon
# and falling back to the disc banner. The card icon only exists once you have
# saved, so this is worth re-running after you have played -- the shortcut then
# picks up the real icon.
Write-Host "==> artwork"
$gcArt = Join-Path $Here 'tools\gc-art.py'
if ((Test-Path -LiteralPath $gcArt) -and (Test-Path -LiteralPath $Python)) {
    & $Python $gcArt $Here
    $ico = Join-Path $Here 'art\icon.ico'
    if (Test-Path -LiteralPath $ico) {
        # Repoint the shortcuts the installer made. They were created before a
        # disc existed, so they could not have had the game's icon until now.
        # ONLY a shortcut that launches THIS folder: the names are fixed, so a
        # second copy (an unzipped package, a test folder) finds the INSTALLED
        # game's shortcuts too, and used to point their icon at itself -- the
        # icon then broke when that copy was deleted.
        $shell = New-Object -ComObject WScript.Shell
        $mine = [IO.Path]::GetFullPath($Here).TrimEnd('\') + '\'
        foreach ($lnk in @(
            (Join-Path ([Environment]::GetFolderPath('Desktop')) 'Ring Out.lnk'),
            (Join-Path ([Environment]::GetFolderPath('Programs')) 'Ring Out\Ring Out.lnk'))) {
            if (Test-Path -LiteralPath $lnk) {
                $sc = $shell.CreateShortcut($lnk)
                $target = $sc.TargetPath
                if ($target -and [IO.Path]::GetFullPath($target).StartsWith($mine, [StringComparison]::OrdinalIgnoreCase)) {
                    $sc.IconLocation = $ico
                    $sc.Save()
                    Write-Host "    icon set on $(Split-Path $lnk -Leaf)"
                } else {
                    Write-Host "    $(Split-Path $lnk -Leaf) launches another copy ($target) -- left alone"
                }
            }
        }
    }
} else {
    Write-Host "    skipped (no gc-art.py or python)"
}

# Bundled post-processing filters (scanlines, CRT). Dolphin only searches
# <userdir>\Shaders, so they are installed there. Existing files are left
# alone so an edited filter is never overwritten.
$shaderSrc = Join-Path $Here 'shaders'
if (Test-Path -LiteralPath $shaderSrc) {
    $shaderDst = Join-Path $Here 'userdata\Shaders'
    New-Item -ItemType Directory -Force -Path $shaderDst | Out-Null
    Get-ChildItem $shaderSrc -Filter *.glsl | ForEach-Object {
        $target = Join-Path $shaderDst $_.Name
        if (-not (Test-Path -LiteralPath $target)) { Copy-Item $_.FullName $target }
    }
}

# SHADER WARM-UP, as setup.sh does on Linux. The first launch compiles Dolphin's
# ubershaders before the game starts (the runtime forces WaitForShadersBeforeStarting
# on), and with an empty cache that is a black window for ~5 minutes on the 2-core
# test laptop (measured 2026-10-02, Vulkan: process start to cache written). Booting
# the game for 10 frames here builds that cache -- Dolphin's in userdata\Cache and the
# driver's own -- so the wait happens during setup, where waiting is expected.
# On a desktop it takes a few seconds. RINGOUT_NO_SHADER_WARMUP skips it.
#
# The game is started directly, not through RingOut.exe: the launcher only adds
# --user-dir and --game, and has no single-instance lock to collide with.
# RINGOUT_DETERMINISM_LOG arms the frame limit; without it the game keeps running.
if (-not $env:RINGOUT_NO_SHADER_WARMUP) {
    Write-Host "==> shaders"
    $uberCache = Get-ChildItem (Join-Path $Here 'userdata\Cache\Shaders') -Filter '*-uber-ps-*.cache' -ErrorAction SilentlyContinue
    if ($uberCache) {
        Write-Host "    already built - skipped."
    } else {
        Write-Host "    starting the game once to build its shader cache (a few seconds on a"
        Write-Host "    desktop, ~5 minutes on a slow laptop). A window opens and closes."
        $warmLog = Join-Path $Here 'work\shader-warmup-frames.log'
        New-Item -ItemType Directory -Force -Path (Split-Path $warmLog) | Out-Null
        Remove-Item -LiteralPath $warmLog -ErrorAction SilentlyContinue
        $env:RINGOUT_DETERMINISM_LOG = $warmLog
        $env:RINGOUT_DETERMINISM_NOHASH = '1'
        $env:RINGOUT_DETERMINISM_FRAMES = '10'
        $warmStart = Get-Date
        try {
            $exe = Join-Path $Here 'bin\moderngekko-run.exe'
            $warmArgs = @('--user-dir', "`"$(Join-Path $Here 'userdata')`"", '--game', "`"$(Join-Path $Here 'game')`"",
                          '--module', "`"$(Join-Path $Here "bin\g${DiscId}_recomp.dll")`"")
            $wp = Start-Process -FilePath $exe -ArgumentList $warmArgs -PassThru -WindowStyle Normal `
                    -RedirectStandardOutput (Join-Path $Here 'userdata\shader-warmup.log') `
                    -RedirectStandardError (Join-Path $Here 'userdata\shader-warmup.err.log')
            if (-not $wp.WaitForExit(900000)) { $wp.Kill() }
        } catch {
            Write-Host "    could not start the game: $($_.Exception.Message)"
        } finally {
            Remove-Item Env:RINGOUT_DETERMINISM_LOG, Env:RINGOUT_DETERMINISM_NOHASH, Env:RINGOUT_DETERMINISM_FRAMES -ErrorAction SilentlyContinue
        }
        if (Get-ChildItem (Join-Path $Here 'userdata\Cache\Shaders') -Filter '*-uber-ps-*.cache' -ErrorAction SilentlyContinue) {
            Write-Host "    done in $([int]((Get-Date) - $warmStart).TotalSeconds) s."
        } else {
            Write-Host "    did not finish - not a problem, the first launch will build them."
            Write-Host "    (details, if any: userdata\shader-warmup.err.log)"
        }
    }
}

# Steam, last, because it may close and restart the player's Steam. Offered
# only where someone can answer: the release gates run this over ssh with
# input redirected, and a scripted build must never edit a Steam library. The
# helper prints one line for every outcome, and its exit code is never ours.
if (-not $NoSteam -and $Python -and ($AddToSteam -or -not [Console]::IsInputRedirected)) {
    # Continue, not Stop: a line the helper writes to stderr must never abort a
    # setup whose build has already succeeded.
    $eapSteam = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $steamPy = Join-Path $Here 'tools\steam_shortcut.py'
    if (Test-Path -LiteralPath $steamPy) {
        Write-Host "==> Steam"
        & $Python $steamPy find | Out-Null
        if ($LASTEXITCODE -ne 0) {
            Write-Host "    Steam not found - skipped."
        } else {
            $answer = 'y'
            # Asked once, here; the helper is then told --yes, so it never asks a
            # second question through the pipe below, where it would be invisible.
            if (-not $AddToSteam) { $answer = Read-Host "  Add Ring Out to Steam? (if Steam is open it is closed and restarted) [Y/n]" }
            if ($answer -match '^[Nn]') {
                Write-Host "    skipped."
            } else {
                $steamArgs = @('add', '--exe', (Join-Path $Here 'RingOut.exe'), '--start-dir', $Here, '--name', 'Soul Calibur 2')
                $steamIco = Join-Path $Here 'art\icon.ico'
                if (Test-Path -LiteralPath $steamIco) { $steamArgs += @('--icon', $steamIco) }
                $steamArgs += '--yes'
                & $Python $steamPy @steamArgs | ForEach-Object { Write-Host "    $_" }
            }
        }
        $global:LASTEXITCODE = 0
    }
    $ErrorActionPreference = $eapSteam
}

Write-Host ""
Write-Host "Setup complete. Run RingOut.exe to play."
