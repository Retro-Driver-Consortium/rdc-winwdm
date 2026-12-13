param(
  [Parameter(Mandatory=$true)][ValidateSet("2000","xp64","2003x64","nt40")][string]$System,
  [Parameter(Mandatory=$true)][ValidateSet("install","refuse","cng")][string]$Mode
)
$ErrorActionPreference = 'Stop'
$env:PYTHONDONTWRITEBYTECODE = '1'
$began = Get-Date
$code = 1
try {
    if ($env:GUESTQ_RROOT) {
        $python = "$($env:GUESTQ_RROOT)\tools\python\python.exe"
    } else {
        $python = (Get-Command python -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source
    }
    $check = ''
    if ($env:GUESTQ_DRYRUN -eq '1') { $check = ' --check' }
    $info = New-Object System.Diagnostics.ProcessStartInfo
    # cmd.exe merges stderr into stdout so run.py's whole output (including
    # tracebacks) is read here and lands in the queue log.
    $info.FileName = $env:ComSpec
    $info.Arguments = '/c ""' + $python + '" -I -B -u "' + "$PSScriptRoot/run.py" + '" ' + $System + ' ' + $Mode + $check + ' 2>&1"'
    $info.WorkingDirectory = $PSScriptRoot
    if ($env:GUESTQ_DRYRUN -ne '1') {
        $info.EnvironmentVariables['TEMP'] = $PSScriptRoot
        $info.EnvironmentVariables['TMP'] = $PSScriptRoot
    }
    $info.UseShellExecute = $false
    $info.RedirectStandardOutput = $true
    $info.CreateNoWindow = $true
    $child = [System.Diagnostics.Process]::Start($info)
    while (($line = $child.StandardOutput.ReadLine()) -ne $null) { Write-Output $line }
    $child.WaitForExit()
    if ($child.ExitCode -eq 3 -and $env:GUESTQ_DRYRUN -eq '1') {
        Write-Output 'BLOCKED-ON-KMDFX64 and the x64 converter output'
    }
    $code = $child.ExitCode
    $child.Dispose()
} finally {
    "exit $code; end $((Get-Date).ToString('HH:mm:ss')); seconds $([int]((Get-Date) - $began).TotalSeconds)"
}
exit $code


