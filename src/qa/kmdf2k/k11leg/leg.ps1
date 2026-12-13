# Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
# SPDX-License-Identifier: GPL-2.0-or-later
param(
    [Parameter(Mandatory, Position=0)][ValidateSet('w2k','w2ksp4','xp','xp64','2003','2003x64','vista','vista64')][string]$Guest,
    [Parameter(Position=1)][string]$PkgName = '',
    [Parameter(Position=2)][string]$Qemu64 = '',
    [switch]$Smp2
)
# leg.ps1 GUEST [PKG] : lane kmdf11-2k, one KMDF 1.11 framework reading (k11_leg.py). Runs on a box through
# GUESTQ_RROOT (bases\, tools\python, tools\qemu, vm\kmdf11-2k) or on this PC.
$ErrorActionPreference = 'Stop'
$started = Get-Date
$id = $env:GUESTQ_ID
if ($env:GUESTQ_OWNER -and $env:GUESTQ_OWNER -ne 'kmdf11-2k') { throw 'Expected owner kmdf11-2k' }
$names = @{ w2k='w2k-sp3.qcow2'; w2ksp4='w2k-sp4.qcow2'; xp='winxp-base.qcow2'; xp64='winxp64-base.qcow2'; '2003'='w2k3-x86-std.qcow2';
            '2003x64'='ws2003x64-base.qcow2'; vista='vista-base.qcow2'; vista64='vista-x64-base.qcow2' }
$profile = @{ w2k='2000'; w2ksp4='2000' }
$rig = if ($profile.ContainsKey($Guest)) { $profile[$Guest] } else { $Guest }
$rroot = $env:GUESTQ_RROOT
if ($rroot) {
    $base = if ($names[$Guest] -like 'vm/*') { "$rroot/$($names[$Guest])" } else { "$rroot/bases/$($names[$Guest])" }
    $python = "$rroot/tools/python/python.exe"
    $qemu = "$rroot/tools/qemu/qemu-system-x86_64.exe"
    $vm = "$rroot/vm/kmdf11-2k"
} else {
    # Run through the guest queue, which names the root of bases, tools and vm.
    throw 'GUESTQ_RROOT required'
}
if (!$PkgName) { $PkgName = 'pkg' }
$pkg = Join-Path $PSScriptRoot $PkgName
$logs = Join-Path $PSScriptRoot 'logs'
New-Item -ItemType Directory -Force -Path $logs | Out-Null
$log = Join-Path $logs "$id.log"
$run = Join-Path $vm $id
$rc = 4
try {
    foreach ($p in @($base, $python, $qemu, (Join-Path $pkg 'K11.TXT'))) {
        if (!$p -or !(Test-Path -LiteralPath $p -PathType Leaf)) { throw "Missing $p" }
    }
    $port = [int]$env:GUESTQ_PORTBASE
    if ($port -lt 1024 -or $port -gt 65516) { throw 'Queue port block required' }
    "start $($started.ToString('HH:mm:ss')) $id $Guest base $base" | Tee-Object -FilePath $log
    $hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $base).Hash.ToLower()
    "base sha256 $hash" | Tee-Object -FilePath $log -Append
    & $python -I -B -u (Join-Path $PSScriptRoot 'k11_leg.py') one --guest $rig --base $base --base-sha256 $hash --pkg $pkg --work $run --port $port --qemu $qemu @(if ($Smp2) { '--smp2' }) |
        Tee-Object -FilePath $log -Append
    $rc = $LASTEXITCODE
} catch {
    $_.ToString() | Tee-Object -FilePath $log -Append
} finally {
    $end = Get-Date
    try {
        $keep = Join-Path $PSScriptRoot "results/$id"
        New-Item -ItemType Directory -Force -Path $keep | Out-Null
        Get-ChildItem -Recurse -File $run -ErrorAction SilentlyContinue |
            Where-Object { $_.Extension -in '.txt','.log','.json','.png' -and $_.Length -lt 2000000 } |
            ForEach-Object { Copy-Item $_.FullName (Join-Path $keep ($_.FullName.Substring($run.Length).TrimStart([char]92,[char]47) -replace '[\\/]','__')) -Force -ErrorAction Stop }
        Remove-Item -Recurse -Force -LiteralPath $run -ErrorAction SilentlyContinue
    } catch { "evidence copy failed: $_" | Tee-Object -FilePath $log -Append }
    "exit $rc; end $($end.ToString('HH:mm:ss')); seconds $([int]($end - $started).TotalSeconds)" | Tee-Object -FilePath $log -Append
}
exit $rc
