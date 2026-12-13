param(
    [Parameter(Mandatory, Position=0)][ValidateSet('xp','vista')][string]$Guest,
    [Parameter(Mandatory, Position=1)][ValidateSet('9','11')][string]$Kmdf,
    [Parameter(Position=2)][string]$PkgName = 'pkg'
)
# leg.ps1 GUEST KMDF [PKG] : lane kmdfconf, one reading of the KMDF conformance client (kconf_leg.py) on Windows XP SP3 or
# Vista SP2 x86 with the framework the client's coinstaller lays (Microsoft's, natively). Runs on a box through GUESTQ_RROOT
# (bases\, tools\python, tools\qemu, vm\kmdfconf) or on this machine (site.json). Writes logs\<id>.log and results\<id>\
# (kc.log, result.json) next to this script; in the tree those folders, pkg\, rig\ and site.json are ignored (.gitignore):
# stage the rig outside the tree to run it.
$ErrorActionPreference = 'Stop'
$started = Get-Date
$id = $env:GUESTQ_ID
if ($env:GUESTQ_OWNER -and $env:GUESTQ_OWNER -ne 'kmdfconf') { throw 'Expected owner kmdfconf' }
$names = @{ xp='winxp-base.qcow2'; vista='vista-base.qcow2' }
$rigName = @{ xp='xp'; vista='vista' }
$rroot = $env:GUESTQ_RROOT
if ($rroot) {
    $base = "$rroot/bases/$($names[$Guest])"
    $python = "$rroot/tools/python/python.exe"
    $qemu = "$rroot/tools/qemu/qemu-system-x86_64.exe"
    $vm = "$rroot/vm/kmdfconf"
} else {
    # on this machine the paths come from site.json next to this script (never tracked): base_xp, base_vista, python,
    # qemu, vm
    $sitePath = Join-Path $PSScriptRoot 'site.json'
    if (!(Test-Path -LiteralPath $sitePath -PathType Leaf)) { throw "Missing $sitePath (base_xp, base_vista, python, qemu, vm)" }
    $site = Get-Content -Raw -Encoding UTF8 -LiteralPath $sitePath | ConvertFrom-Json
    $base = $site.("base_$Guest")
    $python = $site.python
    $qemu = $site.qemu
    $vm = $site.vm
    if (!$vm) { throw 'site.json: vm missing' }
}
$pkg = Join-Path $PSScriptRoot $PkgName
$logs = Join-Path $PSScriptRoot 'logs'
New-Item -ItemType Directory -Force -Path $logs | Out-Null
$log = Join-Path $logs "$id.log"
if ($id -notmatch '^kmdfconf-[A-Za-z0-9._-]{1,80}$') { throw 'Expected a kmdfconf queue ID' }
$run = Join-Path $vm $id
$created = $false
$rc = 4
try {
    if (Test-Path -LiteralPath $run) { throw "Run folder $run exists already" }
    $created = $true
    foreach ($p in @($base, $python, $qemu, (Join-Path $pkg "pkg$Kmdf/rdckc$Kmdf.inf"), (Join-Path $pkg 'SIGNING.REG'))) {
        if (!$p -or !(Test-Path -LiteralPath $p -PathType Leaf)) { throw "Missing $p" }
    }
    $port = [int]$env:GUESTQ_PORTBASE
    if ($port -lt 1024 -or $port -gt 65516) { throw 'Queue port block required' }
    "start $($started.ToString('HH:mm:ss')) $id $Guest kmdf 1.$Kmdf base $base" | Tee-Object -FilePath $log
    $hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $base).Hash.ToLower()
    "base sha256 $hash" | Tee-Object -FilePath $log -Append
    & $python -I -B -u (Join-Path $PSScriptRoot 'kconf_leg.py') one --guest $rigName[$Guest] --kmdf $Kmdf --base $base --base-sha256 $hash --pkg $pkg --work $run --port $port --qemu $qemu |
        Tee-Object -FilePath $log -Append
    $rc = $LASTEXITCODE
} catch {
    $_.ToString() | Tee-Object -FilePath $log -Append
} finally {
    $end = Get-Date
    try {
        $keep = Join-Path $PSScriptRoot "results/$id"
        New-Item -ItemType Directory -Force -Path $keep | Out-Null
        # the evidence: texts, logs, records and screens below 4 MB, and kc.log, result.json and the debug console
        # captures whatever their size
        Get-ChildItem -Recurse -File $run -ErrorAction SilentlyContinue |
            Where-Object { $_.Extension -in '.txt','.log','.json','.png' -and ($_.Length -lt 4000000 -or
                $_.Name -in 'kc.log','result.json' -or $_.Name -like 'debugcon-*.log') } |
            ForEach-Object { Copy-Item $_.FullName (Join-Path $keep ($_.FullName.Substring($run.Length).TrimStart([char]92,[char]47) -replace '[\\/]','__')) -Force -ErrorAction Stop }
        foreach ($need in @('kc.log', 'result.json')) {
            # the reading writes them in its guest's folder, copied here flattened: <guest>__kc.log, <guest>__result.json
            if (!(Test-Path -LiteralPath (Join-Path $keep "$($rigName[$Guest])__$need") -PathType Leaf)) {
                throw "evidence $need missing"
            }
        }
        if ($created) { Remove-Item -Recurse -Force -LiteralPath $run -ErrorAction SilentlyContinue }
    } catch {
        # the run folder stays for a look by hand, and the reading does not pass
        "evidence copy failed: $_ (run folder kept)" | Tee-Object -FilePath $log -Append
        if ($rc -eq 0) { $rc = 5 }
    }
    "exit $rc; end $($end.ToString('HH:mm:ss')); seconds $([int]($end - $started).TotalSeconds)" | Tee-Object -FilePath $log -Append
}
exit $rc
