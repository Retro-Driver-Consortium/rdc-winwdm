# run-kmdf9x.ps1 SYSTEM [-Trace] [-IntLog]: one KMDF-on-9x reading (design record 0084), SYSTEM 95osr2|98fe|98se|me.
# Portable: on a box (GUESTQ_RROOT set, or under a remote-usage folder at the root of drive C or D) it uses the box's python, QEMU and
# bases; else this machine's. Owner name kmdf-9x. Writes logs\<id>.log with its end line, results\<id>\ with the run's
# evidence (checks.txt, result.json, inputs.json, floppy files, debug consoles, screens). Exit: the rig's, 4 missing file.
param([Parameter(Mandatory)][ValidateSet('95osr2','98fe','98se','me')][string]$System, [switch]$Trace, [switch]$IntLog)
$ErrorActionPreference = "Continue"
$t0 = Get-Date
$L = $PSScriptRoot
$Owner = if ($env:GUESTQ_OWNER) { $env:GUESTQ_OWNER } else { "kmdf-9x" }
$RR = $null
if ($env:GUESTQ_RROOT) { $RR = $env:GUESTQ_RROOT.TrimEnd([char]92) }
elseif ($L.ToLower() -match '^([cd]:\\remote-usage)') { $RR = $Matches[1] }
if ($RR) {
    $Py = "$RR\tools\python\python.exe"; $Q = "$RR\tools\qemu\qemu-system-i386.exe"; $env:PYTHONPATH = "$RR\tools\pylib"
    $Bd = "$RR\bases"; $V = "$RR\vm\$Owner"
} else {
    # This machine's tools and folders come from the environment (KMDF9X_PYTHON, KMDF9X_QEMU,
    # KMDF9X_BASES, KMDF9X_VM); python and QEMU default to the ones on PATH.
    $Py = if ($env:KMDF9X_PYTHON) { $env:KMDF9X_PYTHON } else { (Get-Command python.exe -ErrorAction SilentlyContinue).Source }
    $Q = if ($env:KMDF9X_QEMU) { $env:KMDF9X_QEMU } else { (Get-Command qemu-system-i386.exe -ErrorAction SilentlyContinue).Source }
    if (-not $env:KMDF9X_BASES -or -not $env:KMDF9X_VM) { "set KMDF9X_BASES and KMDF9X_VM to run on this machine"; exit 4 }
    $Bd = $env:KMDF9X_BASES; $V = Join-Path $env:KMDF9X_VM $Owner
}
$Base = switch ($System) { "95osr2" { if ($RR) { "$Bd\dos-win95-osr2.img" } else { "$Bd\w95osr2.img" } } "98fe" { "$Bd\w98fe-base.img" } "98se" { "$Bd\w98se-nonusb.qcow2" } "me" { "$Bd\winme-stock-base.qcow2" } }
$Id = if ($env:GUESTQ_ID) { $env:GUESTQ_ID } else { "kmdf9x-$System-" + $t0.ToString("HHmmss") }
$Port = if ($env:GUESTQ_PORTBASE) { [int]$env:GUESTQ_PORTBASE } else { 47800 }
New-Item -ItemType Directory -Force -Path "$L\logs", "$L\results", $V | Out-Null
$Log = "$L\logs\$Id.log"
function Say([string]$m) { $m; Add-Content -Encoding ascii -Path $Log -Value $m }
function End([int]$code) {
    $t1 = Get-Date
    Say ("exit $code; end " + $t1.ToString("HH:mm:ss") + "; seconds " + [int]($t1 - $t0).TotalSeconds)
    exit $code
}
Say "start $($t0.ToString('HH:mm:ss')) owner $Owner system $System id $Id remote $([bool]$RR) port $Port base $Base"
foreach ($f in @($Base, $Q, $Py, "$L\kmdf9x_rig.py", "$L\run.py", "$L\pay\WKW120.VXD", "$L\pay\AX88179_178A.SYS")) {
    if (-not (Test-Path -LiteralPath $f)) { Say "missing: $f"; End 4 }
}
Say ((Get-Content "$L\pay\SHA256.txt" -ErrorAction SilentlyContinue) -join "`n")
$run = "$V\$Id"
if (Test-Path -LiteralPath $run) { Say "run folder exists, refusing: $run"; End 4 }
$env:PYTHONDONTWRITEBYTECODE = "1"
$a = @("-u", "-B", "$L\kmdf9x_rig.py", $System, "--base", $Base, "--run", $run, "--qemu", $Q, "--port", "$Port")
if ($Trace) { $a += "--trace" }
if ($IntLog) { $a += "--intlog" }
& $Py @a 2>&1 | ForEach-Object { Say ("$_") }
$code = $LASTEXITCODE
$out = "$L\results\$Id"
New-Item -ItemType Directory -Force -Path $out | Out-Null
Copy-Item -Recurse -Force "$run\*" $out -Exclude "disk.qcow2", "seed.raw" -ErrorAction SilentlyContinue
Remove-Item -Recurse -Force -LiteralPath $run -ErrorAction SilentlyContinue
End $code
