# run-kmdf9x-net.ps1 LEG (98se|me): the vendor KMDF AX88179 driver against the AX88179 emulator on Windows 98 SE or Me
# (design record 0084). Portable: on a box (GUESTQ_RROOT set, or under a remote-usage folder at the root of drive C or D) it uses the
# box's python, QEMU and bases; else this machine's. Owner kmdf-9x. Writes logs\<id>.log with its end line and
# results\<id>\ with the run's evidence. Exit: the rig's (0 every check passed, 1 not), 4 a file or base missing.
param([Parameter(Mandatory)][ValidateSet('98se','me')][string]$Leg)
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
$Base = if ($Leg -eq "me") { "$Bd\winme-stock-base.qcow2" } else { "$Bd\w98se-nonusb.qcow2" }
$Id = if ($env:GUESTQ_ID) { $env:GUESTQ_ID } else { "kmdf9xnet-$Leg-" + $t0.ToString("HHmmss") }
$Port = if ($env:GUESTQ_PORTBASE) { [int]$env:GUESTQ_PORTBASE } else { 47900 }
New-Item -ItemType Directory -Force -Path "$L\logs", "$L\results", $V | Out-Null
$Log = "$L\logs\$Id.log"
function Say([string]$m) { $m; Add-Content -Encoding ascii -Path $Log -Value $m }
function End([int]$code) {
    $t1 = Get-Date
    Say ("exit $code; end " + $t1.ToString("HH:mm:ss") + "; seconds " + [int]($t1 - $t0).TotalSeconds)
    exit $code
}
Say "start $($t0.ToString('HH:mm:ss')) owner $Owner leg $Leg id $Id remote $([bool]$RR) port $Port base $Base"
foreach ($f in @($Base, $Q, $Py, "$L\kmdf9x_net_rig.py", "$L\wkn51n_rig.py", "$L\tests\guests\run_e0.py", "$L\e0cm\E0CM.EXE",
                 "$L\kit\WKN51.VXD", "$L\w120\WKW120.VXD", "$L\pay\ax88179_178a.sys", "$L\emu\ax88179\axemu.py")) {
    if (-not (Test-Path -LiteralPath $f)) { Say "missing: $f"; End 4 }
}
Say ((Get-Content "$L\SHA256.txt" -ErrorAction SilentlyContinue) -join "`n")
$run = "$V\$Id"
if (Test-Path -LiteralPath $run) { Say "run folder exists, refusing: $run"; End 4 }
$env:PYTHONDONTWRITEBYTECODE = "1"
$a = @("-u", "-B", "$L\kmdf9x_net_rig.py", "--guest", $Leg, "--base", $Base, "--stage", $L, "--work", $run, "--port", "$Port",
       "--qemu", $Q, "--python", $Py)
& $Py @a 2>&1 | ForEach-Object { Say ("$_") }
$code = $LASTEXITCODE
$out = "$L\results\$Id"
New-Item -ItemType Directory -Force -Path $out | Out-Null
$g = "$run\$Leg"
if (Test-Path -LiteralPath $g) {
    Get-ChildItem -LiteralPath $g -File | Where-Object { $_.Extension -in ".txt", ".json", ".log", ".out" } | Copy-Item -Destination $out -ErrorAction SilentlyContinue
    foreach ($d in @("screens", "logs")) { if (Test-Path -LiteralPath "$g\$d") { Copy-Item -Recurse -LiteralPath "$g\$d" -Destination $out -ErrorAction SilentlyContinue } }
    Remove-Item -Recurse -Force -LiteralPath $run -ErrorAction SilentlyContinue
} else { Say "no run files at $g" }
End $code
