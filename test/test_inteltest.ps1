# Runs the startup part of inteltest.ps1 with pretend system commands: nothing is restarted
# and no task is touched. Without -Case it runs all cases at the same time, about 45 seconds.
param([string]$Case)
$ErrorActionPreference = 'Stop'

$cases = [ordered]@{
    'normal'       = 'loader start: removes the task, then orders the restart'
    'no-intel'     = 'start without the loader: stays armed, no restart'
    'late-intel'   = 'the Intel GPU appears after a few seconds'
    'task-stays'   = 'the task cannot be removed: no restart, or it would never end'
    'order-fails'  = 'the timed restart is refused: restarts at the end instead'
    'driver-fails' = 'the Intel driver has failed: starts it once more'
    'rehearsal'    = 'rehearsal: logs, restarts the working driver, no restart of the Mac'
}

if (-not $Case) {
    $running = foreach ($name in $cases.Keys) {
        $out = Join-Path $env:TEMP "gmux-inteltest-$name.txt"
        $process = Start-Process powershell.exe -PassThru -WindowStyle Hidden -RedirectStandardOutput $out `
            -ArgumentList '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$PSCommandPath`"", '-Case', $name
        [pscustomobject]@{ Name = $name; Out = $out; Process = $process }
    }
    $failed = 0
    foreach ($r in $running) {
        $ended = $r.Process.WaitForExit(100000)
        if (-not $ended) { $r.Process.Kill() }
        $text = Get-Content -LiteralPath $r.Out -Raw
        $ok = $ended -and $text -match '(?m)^PASS'
        if (-not $ok) { $failed++ }
        "$(if ($ok) { 'ok  ' } else { 'FAIL' }) $($cases[$r.Name])"
        if (-not $ok) { $text }
        Remove-Item -LiteralPath $r.Out -Force
    }
    if ($failed) { "$failed case(s) FAILED"; exit 1 }
    'all cases passed'
    exit 0
}

# The script finds these functions before the real programs of the same name.
$global:calls = @()
$global:taskExists = $true
$global:asked = 0
$global:Case = $Case
function global:pnputil.exe {
    if ($args -contains '/restart-device') { $global:calls += 'driver'; $global:LASTEXITCODE = 0; return }
    $global:asked++
    $global:LASTEXITCODE = 0
    if ($global:Case -eq 'no-intel' -or ($global:Case -eq 'late-intel' -and $global:asked -lt 3)) { 'PCI\VEN_1002&DEV_7340' }
    else { 'PCI\VEN_1002&DEV_7340', 'PCI\VEN_8086&DEV_3E9B&SUBSYS_019C106B' }
}
function global:cmd.exe {
    if ("$args" -match '/delete') {
        $global:calls += 'delete'
        if ($global:Case -ne 'task-stays') { $global:taskExists = $false }
    }
    $global:LASTEXITCODE = if ($global:taskExists) { 0 } else { 1 }
}
function global:shutdown.exe {
    $time = $args[[array]::IndexOf($args, '/t') + 1]
    $global:calls += "restart-$time$(if ($args -contains '/f') { '-forced' })"
    $global:LASTEXITCODE = if ($global:Case -eq 'order-fails' -and $time -ne 0) { 5 } else { 0 }
}

function global:logman.exe { $global:calls += "log-$($args[0])"; $global:LASTEXITCODE = 0 }
if ($Case -eq 'driver-fails') {
    Import-Module PnpDevice      # later it would replace the pretend one
    function global:Get-PnpDevice {
        PnpDevice\Get-PnpDevice @args | Select-Object * | ForEach-Object { if ($_.InstanceId -match 'DEV_3E9B') { $_.Status = 'Error' }; $_ }
    }
}

# Never go on if the real programs would run.
foreach ($name in 'pnputil.exe', 'cmd.exe', 'shutdown.exe', 'logman.exe') {
    if ((& { Get-Command $name }).CommandType -ne 'Function') { throw "The pretend $name is not in place." }
}

$folder = Join-Path $env:TEMP "gmux-inteltest-$Case-$PID"
New-Item -ItemType Directory $folder | Out-Null
try {
    Copy-Item (Join-Path $PSScriptRoot '..\inteltest.ps1'), (Join-Path $PSScriptRoot '..\out\gpuinfo.exe') $folder
    $problem = ''
    try {
        if ($Case -eq 'rehearsal') { & "$folder\inteltest.ps1" startup -Rehearsal } else { & "$folder\inteltest.ps1" startup -Seconds 60 }
    } catch { $problem = "$_" }
    $result = Get-ChildItem $folder -Filter 'result-*.txt'
    $text = if ($result) { Get-Content -LiteralPath $result.FullName -Raw } else { '' }
    $complete = $text -match '(?m)^--- complete' -and $text -match 'GPU     ' -and $text -match 'screen  .+ on (AMD|INTEL): '

    $want = @{
        'normal' = 'delete restart-60-forced log-stop'; 'late-intel' = 'delete restart-60-forced log-stop'; 'no-intel' = ''; 'task-stays' = 'delete'
        'driver-fails' = 'delete restart-60-forced driver log-stop'
        'order-fails' = 'delete restart-60-forced log-stop restart-0-forced'; 'rehearsal' = 'delete log-create driver log-stop'
    }[$Case]
    $ok = "$global:calls" -eq $want
    if ($Case -eq 'no-intel') { $ok = $ok -and -not $result -and $global:taskExists -and -not $problem }
    elseif ($Case -eq 'task-stays') { $ok = $ok -and $problem -match 'could not be removed' }
    else { $ok = $ok -and $complete -and -not $problem -and ($Case -ne 'driver-fails' -or $text -match 'Intel.+: Error, .+, reason') }
    if ($ok) { 'PASS' } else { "commands: '$global:calls', wanted '$want'"; "problem: $problem"; $text }
} finally { Remove-Item -LiteralPath $folder -Recurse -Force }
