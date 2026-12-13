# k2k-leg.ps1 OS DRIVER STUB : lane kmdf2k, one reading of a vendor KMDF NDIS driver on Windows 2000 (rtm, sp3, sp4)
# against a usb-redir device emulator. Portable: paths come from where this file lies (box3 or main machine).
# Writes logs\<id>.log (with its own end line) and results\<id>\ (the rig's run folder is copied there).
param([string]$Os = "rtm", [string]$Driver = "ax772b", [string]$Stub = "none", [string]$Extra = "")
$ErrorActionPreference = "Continue"
$t0 = Get-Date
$L = $PSScriptRoot
$Owner = if ($env:GUESTQ_OWNER) { $env:GUESTQ_OWNER } else { "kmdf2k" }
$RR = $null
if ($env:GUESTQ_RROOT) { $RR = $env:GUESTQ_RROOT.TrimEnd([char]92) } elseif ($L.ToLower() -match '^([cd]:\\remote-usage)') { $RR = $Matches[1] }
if ($RR) {
    $Py = "$RR\tools\python\python.exe"; $Qemu = "$RR\tools\qemu\qemu-system-i386.exe"
    $V = "$RR\vm\$Owner"; $Bd = "$RR\bases"
} else {
    $Py = "$env:USERPROFILE\scoop\apps\python\current\python.exe"
    $Qemu = "$env:USERPROFILE\scoop\apps\qemu\current\qemu-system-i386.exe"
    $V = "E:\rdc-usb-vm\$Owner"; $Bd = "E:\rdc-usb-vm\bases"
}
$Base = switch ($Os) { "rtm" { "$Bd\w2k-rtm.qcow2" } "sp3" { "$Bd\w2k-sp3.qcow2" } "sp4" { "$Bd\win2k-sp4-x86-q35-base.qcow2" } "w2k3" { "$Bd\w2k3-x86-std.qcow2" } "xp" { "$Bd\winxp-sp2-x86.qcow2" } }
if ($Os -eq "sp4" -and -not (Test-Path $Base)) { $Base = "E:\rdc-usb-vm\nvme34t\cxG2-remote-qa\bases\win2k-sp4-x86-q35-base.qcow2" }
$Machine = if ($Os -eq "sp4") { "q35" } else { "pc" }
$Id = if ($env:GUESTQ_ID) { $env:GUESTQ_ID } else { "k2k-$Os-$Driver-$Stub-" + $t0.ToString("HHmmss") }
$Port = if ($env:GUESTQ_PORTBASE) { [int]$env:GUESTQ_PORTBASE } else { 47100 }
New-Item -ItemType Directory -Force -Path "$L\logs", "$L\results", $V | Out-Null
$Log = "$L\logs\$Id.log"
function Say([string]$m) { $m; Add-Content -Encoding ascii -Path $Log -Value $m }
Say "start $($t0.ToString('HH:mm:ss')) k2k $Os $Driver stub=$Stub id $Id port $Port base $Base"
if (-not (Test-Path $Base)) { Say "base missing"; Say "exit 4"; exit 4 }
$run = "$V\$Id"
$env:PYTHONPATH = ""
$ex = @(); if ($Extra) { $ex = $Extra -split " " }
if ($Extra -eq "real") { $ex = @("--real") }
if ($Os -eq "sp4") { $ex += @("--cpu", "pentium3") }
if ($Os -ne "rtm") { $ex += @("--layout", "dvorak") }
if ($Os -eq "sp3") { $ex += @("--logon-rounds", "3", "--boot-wait", "150") }
if ($Os -eq "w2k3" -or $Os -eq "xp") { $ex += @("--acpi", "on", "--mem", "1024") }
& $Py -I -B "$L\rig\run_k2k.py" --qemu $Qemu --base $Base --run $run --port $Port --driver $Driver --stub $Stub --machine $Machine --label $Id @ex 2>&1 | ForEach-Object { Say "$_" }
$code = $LASTEXITCODE
New-Item -ItemType Directory -Force -Path "$L\results\$Id" | Out-Null
Copy-Item -Recurse -Force "$run\*" "$L\results\$Id" -Exclude "disk.qcow2"
Remove-Item -Force "$run\disk.qcow2" -ErrorAction SilentlyContinue
$t1 = Get-Date
Say ("exit $code; end " + $t1.ToString("HH:mm:ss") + "; seconds " + [int]($t1 - $t0).TotalSeconds)
exit $code
