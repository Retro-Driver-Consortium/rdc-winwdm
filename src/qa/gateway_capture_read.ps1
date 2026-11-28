# Guest queue wrapper for the Windows 95 capture readings (record 0053).
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
param(
    [Parameter(Mandatory, Position = 0)]
    [ValidateSet('osr2-strm', 'w95-alias', 'osr2-alias', 'osr2-avs')][string]$Leg,
    [switch]$Prepare
)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$attempt = switch ($Leg) {
    'osr2-strm' { 3 }
    'osr2-avs' { 1 }
    default { 2 }
}
$job = "avs-c-$Leg-$attempt"
if ($Prepare) {
    $job = "prepare-$Leg-$PID"
    $port = 46000
} else {
    if ($env:GUESTQ_OWNER -ne 'avs' -or $env:GUESTQ_ID -ne $job -or $env:GUESTQ_PORTBASE -notmatch '^\d+$') {
        throw 'Run through the guest queue, or pass -Prepare to assemble media only.'
    }
    $port = [int]$env:GUESTQ_PORTBASE
}

$started = Get-Date
$logs = Join-Path $root 'logs'
New-Item -ItemType Directory -Force -Path $logs | Out-Null
$log = Join-Path $logs "$job.log"
$run = Join-Path $root "runs/$job"
$code = 4
function Say([string]$Line) {
    Write-Output $Line
    Add-Content -LiteralPath $log -Encoding ascii -Value $Line
}
try {
    Say "start $job port $port"
    Say "result $run/result.json"
    $local = Get-Content -Raw -LiteralPath "$root/LOCAL.json" | ConvertFrom-Json
    $base = if ($Leg -eq 'w95-alias') { $local.retail } else { $local.osr2 }
    $commit = (Get-Content -Raw -LiteralPath "$root/COMMIT.txt").Trim()
    if ($commit -notmatch '^[0-9a-f]{40}$') { throw 'Invalid source commit' }
    foreach ($line in Get-Content -LiteralPath "$root/SHA256.txt") {
        $hash, $name = $line -split '  ', 2
        if ((Get-FileHash -LiteralPath (Join-Path $root $name)).Hash -ne $hash) { throw "Hash mismatch for $name" }
    }
    $options = @($Leg, '--base', $base, '--boot', "$root/pkg/BOOT98SE.IMG", '--pkg', "$root/pkg",
                 '--run', $run, '--rig', "$root/rig", '--qemu', $local.qemu, '--port', "$port", '--commit', $commit)
    if ($Prepare) { $options += '--prepare' }
    $env:TEMP = $root
    $env:TMP = $root
    $ErrorActionPreference = 'Continue'
    & $local.python -I -B -u "$root/gateway_capture_read.py" @options 2>&1 | ForEach-Object { Say "$_" }
    $code = $LASTEXITCODE
    $ErrorActionPreference = 'Stop'
} catch {
    Say $_.Exception.Message
} finally {
    $ended = Get-Date
    Say ('exit {0} end {1:HH:mm:ss} elapsed {2}s' -f $code, $ended, [int]($ended - $started).TotalSeconds)
}
exit $code
