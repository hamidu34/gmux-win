# For the one boot in which gpuselect-intel.efi gives the panel to the Intel GPU. The screen
# may stay black then, so a startup task writes down what Windows sees and restarts the Mac.
# A boot log of the graphics drivers runs too. If the Intel driver has failed, the task
# starts it once more.
#
#   rehearse  run it once now, without restarting the Mac, and show the result; it restarts
#             the working Intel driver, which gives a log to compare with
#   arm       install the task and the boot log for the next start through the loader
#   disarm    remove both and the folder; the results move to out\reports
#   startup   what the task runs; not for use by hand
#
# Run the first three as administrator. Add -WhatIf to change nothing.
#
# A start without the loader does not trigger the task: the firmware then hides the Intel GPU.
# It deletes itself before it orders the restart, so it cannot restart the Mac twice.
# To stop the restart while it counts down: shutdown /a
# With -NoBootLog, arm leaves out the boot log; the setup program uses that.
[CmdletBinding(SupportsShouldProcess)]
param(
    [Parameter(Mandatory)][ValidateSet('rehearse', 'arm', 'disarm', 'startup')][string]$Do,
    [ValidateRange(20, 600)][int]$Seconds = 180,
    [switch]$Rehearsal,
    [switch]$NoBootLog
)

$ErrorActionPreference = 'Stop'
$task = 'gmux-win-intel-test'
# Only administrators can write there. The task runs as SYSTEM, so its files must not be
# in a folder that any program of the user can change.
$folder = Join-Path $env:ProgramFiles 'gmux-win-test'
$reports = Join-Path $PSScriptRoot 'out\reports'

# The boot log. Windows starts it before the graphics drivers, from this key.
$session = 'gmux-win-gfx'
$autologger = "HKLM:\SYSTEM\CurrentControlSet\Control\WMI\Autologger\$session"
$everything = 'ffffffffffffffff'
$providers = [ordered]@{
    # Windows' graphics kernel: starts, screens, power, driver messages and errors. The
    # keywords for every frame and every GPU job are left out.
    '802ec45a-1e99-4b83-9920-87c98277ba9d' = '0000000040430701'
    # More from dxgkrnl.sys; these events describe themselves.
    '07785021-a524-4ded-8137-8ab5c9390fa8' = $everything
    '221d444c-d07e-4fde-b425-15b746cf535b' = $everything
    '6d1b249d-131b-468a-899b-fb0ad9551772' = $everything
    '703fcc13-b66f-5868-ddd9-e2db7f381ffb' = $everything
    '8d8551e7-55df-4f9e-b8cc-c6ee1653f004' = $everything
    '8d8551e8-55df-4f9e-b8cc-c6ee1653f004' = $everything
    'af2ae1c8-cf6d-4268-8159-fcce3c2e67db' = $everything
    'c6998471-62cd-424d-a9a3-fe4c1fa378a4' = $everything
    'deb96c0a-d2d9-5868-a5d5-50ee13513c8b' = $everything
    # What igdkmd64.sys 31.0.101.2141 registers. Only the first has a public description.
    'f70d4be7-78e4-4edf-91a9-0c1341d500db' = $everything
    '6381f857-7661-4b04-9521-288319e75f12' = $everything
    '73e110cb-5193-48b2-aa34-ad12a63003b2' = $everything
    '90f8afc2-3f92-4da3-a4c1-c933a74d2aec' = $everything
    'abfcc127-b87e-4bf3-a1f7-e6c9364bb321' = $everything
    'dbbf40dd-5e4f-4528-8a43-bbf62db6e401' = $everything
}

function Install-BootLog {
    New-Item -Path $autologger -Force | Out-Null
    $values = @{ Start = 1; LogFileMode = 1; MaxFileSize = 1024; BufferSize = 256; MinimumBuffers = 32
        MaximumBuffers = 256; FlushTimer = 1; ClockType = 1 }      # sizes in MB and KB
    foreach ($name in $values.Keys) { New-ItemProperty -Path $autologger -Name $name -PropertyType DWord -Value $values[$name] | Out-Null }
    New-ItemProperty -Path $autologger -Name Guid -PropertyType String -Value "{$([guid]::NewGuid())}" | Out-Null
    New-ItemProperty -Path $autologger -Name FileName -PropertyType String -Value (Join-Path $folder 'graphics-boot.etl') | Out-Null
    foreach ($id in $providers.Keys) {
        $key = "$autologger\{$id}"
        New-Item -Path $key | Out-Null
        New-ItemProperty -Path $key -Name Enabled -PropertyType DWord -Value 1 | Out-Null
        New-ItemProperty -Path $key -Name EnableLevel -PropertyType DWord -Value 255 | Out-Null
        New-ItemProperty -Path $key -Name MatchAnyKeyword -PropertyType QWord -Value ([Convert]::ToInt64($providers[$id], 16)) | Out-Null
    }
}

function Remove-BootLog {
    if (Test-Path -LiteralPath $autologger) { Remove-Item -LiteralPath $autologger -Recurse -Force }
}

# The same log, started by hand for the rehearsal.
function Start-Log {
    $list = Join-Path $PSScriptRoot 'providers.txt'
    $providers.Keys | ForEach-Object { "{$_} 0x$($providers[$_]) 0xff" } | Set-Content -LiteralPath $list -Encoding Ascii
    & logman.exe create trace $session -ets -o (Join-Path $PSScriptRoot 'graphics-rehearsal.etl') -f bin -max 1024 -bs 256 -nb 32 256 -pf $list
}

function Test-Task {
    & cmd.exe /d /c "schtasks.exe /query /tn $task >nul 2>nul"
    return $LASTEXITCODE -eq 0
}

function Remove-Task {
    & cmd.exe /d /c "schtasks.exe /delete /f /tn $task >nul 2>nul"
    if (Test-Task) { throw "The task '$task' could not be removed." }
}

# pnputil and schtasks work without WMI, which can be slow or stuck when a driver is.
function Test-IntelGpu {
    return [bool]((& pnputil.exe /enum-devices /connected /class Display) -match 'VEN_8086&DEV_3E9B')
}

# Goes to the disk at once: the next thing to happen may be the power button.
function Save-Text([string]$Text) {
    $bytes = [Text.Encoding]::UTF8.GetBytes("$Text`r`n")
    $file = New-Object IO.FileStream $script:log, 'Append', 'Write', 'Read'
    try { $file.Write($bytes, 0, $bytes.Length); $file.Flush($true) } finally { $file.Dispose() }
}

function Get-Screens {
    foreach ($gpu in Get-PnpDevice -Class Display -PresentOnly) {
        $why = if ($gpu.Status -ne "OK") {
            $code = (Get-PnpDeviceProperty -InstanceId $gpu.InstanceId -KeyName DEVPKEY_Device_ProblemStatus -WhatIf:$false).Data
            ", reason $(if ($null -ne $code) { "0x{0:x8}" -f $code } else { "not given" })"
        }
        "GPU     $($gpu.FriendlyName): $($gpu.Status), $($gpu.Problem)$why"
    }
    foreach ($screen in Get-PnpDevice -Class Monitor -PresentOnly -ErrorAction SilentlyContinue) {
        $parent = (Get-PnpDeviceProperty -InstanceId $screen.InstanceId -KeyName DEVPKEY_Device_Parent -WhatIf:$false).Data
        $on = if ($parent -match 'VEN_8086') { 'INTEL' } elseif ($parent -match 'VEN_1002') { 'AMD' } else { $parent }
        "screen  $($screen.FriendlyName) on ${on}: $($screen.Status), $($screen.InstanceId)"
    }
    foreach ($link in Get-CimInstance -Namespace root\wmi -ClassName WmiMonitorConnectionParams -ErrorAction SilentlyContinue) {
        "link    $($link.InstanceName): active $($link.Active), type $('0x{0:x}' -f $link.VideoOutputTechnology)"
    }
}

function Get-IntelGpu { Get-PnpDevice -PresentOnly -InstanceId 'PCI\VEN_8086&DEV_3E9B*' -ErrorAction SilentlyContinue | Select-Object -First 1 }

# Saves what Windows sees, whenever it changes.
function Watch-Screens([double]$For) {
    $until = (Get-Date).AddSeconds($For)
    do {
        $now = try { (Get-Screens) -join "`r`n" } catch { "failed: $_" }
        if ($now -ne $script:last) { Save-Text "--- $(Get-Date -Format 'HH:mm:ss')`r`n$now"; $script:last = $now }
        Start-Sleep -Seconds 3
    } while ((Get-Date) -lt $until)
}

function Invoke-Startup {
    $start = Get-Date
    if (-not $Rehearsal) {
        while (-not (Test-IntelGpu)) {
            if (((Get-Date) - $start).TotalSeconds -gt 30) { return }     # a normal start: stay armed
            Start-Sleep -Seconds 2
        }
    }

    # First the way back. Without a removed task there is no restart, or it could go on forever.
    if ($PSCmdlet.ShouldProcess($task, 'Remove the startup task')) { Remove-Task }
    $ordered = $true
    if (-not $Rehearsal -and $PSCmdlet.ShouldProcess('this Mac', "Restart after $Seconds seconds")) {
        & shutdown.exe /r /f /t $Seconds /c 'gmux-win test: this Mac restarts by itself. To stop that, run: shutdown /a'
        $ordered = $LASTEXITCODE -eq 0
    }

    $boot = (Get-Date).AddMilliseconds(-[double][Diagnostics.Stopwatch]::GetTimestamp() * 1000 / [Diagnostics.Stopwatch]::Frequency)
    $kind = if ($WhatIfPreference) { 'dry run' } elseif ($Rehearsal) { 'rehearsal' } else { 'test' }
    Save-Text "gmux-win ${kind}: $($start.ToString('yyyy-MM-dd HH:mm:ss')), Windows started $($boot.ToString('HH:mm:ss')), restart ordered: $($ordered -and $kind -eq 'test')"
    if ($PSCmdlet.ShouldProcess($session, 'Remove the boot log from the next starts')) {
        try { Remove-BootLog } catch { Save-Text "boot log not removed: $_" }
    }
    if ($Rehearsal -and $PSCmdlet.ShouldProcess($session, 'Start the graphics log')) { Save-Text "log: $(Start-Log)" }

    # The restart comes at $Seconds; be done well before it.
    $watch = if ($kind -eq 'test') { [math]::Max(9, $Seconds - 60) } else { 27 }
    $script:last = ''
    Watch-Screens ($watch / 3)

    Save-Text "--- $(Get-Date -Format 'HH:mm:ss') events"
    try {
        Get-WinEvent -FilterHashtable @{ LogName = 'System'; StartTime = $boot } |
            Where-Object { $_.ProviderName -match '^Display$|igfx|amdkmdag|amdwddmg|WHEA|BugCheck' -or $_.Id -in 41, 4101, 6008 } |
            Select-Object -First 20 | ForEach-Object { Save-Text "$($_.TimeCreated.ToString('HH:mm:ss')) $($_.ProviderName) $($_.Id): $($_.Message -replace '\s+', ' ')" }
    } catch { Save-Text "none, or not readable: $_" }
    Save-Text "--- $(Get-Date -Format 'HH:mm:ss') gpuinfo"
    try { Save-Text ((& (Join-Path $PSScriptRoot $gpuinfo) | Where-Object { $_ -notmatch 'DisplayPort external' }) -join "`r`n") } catch { Save-Text "failed: $_" }

    # Last, because it may hang; everything above is saved by now.
    $gpu = Get-IntelGpu
    if ($gpu -and ($Rehearsal -or $gpu.Status -ne 'OK') -and $PSCmdlet.ShouldProcess($gpu.InstanceId, 'Start the Intel driver once more')) {
        Save-Text "--- $(Get-Date -Format 'HH:mm:ss') starting the Intel driver once more"
        try { Save-Text ((& pnputil.exe /restart-device $gpu.InstanceId) -join ' ') } catch { Save-Text "failed: $_" }
        $script:last = ''
        Watch-Screens ($watch / 2)
    }
    if ($PSCmdlet.ShouldProcess($session, 'Stop the graphics log')) { Save-Text "log: $((& logman.exe stop $session -ets) -join ' ')" }
    Save-Text '--- complete'

    if (-not $ordered) { & shutdown.exe /r /f /t 0 }
}

function Install-Task([string]$Arguments, [switch]$AtStartup) {
    New-Item -ItemType Directory -Force $folder | Out-Null
    Copy-Item -LiteralPath $PSCommandPath, (Join-Path $PSScriptRoot 'out\gpuinfo.exe') -Destination $folder -Force
    $file = Join-Path $folder (Split-Path $PSCommandPath -Leaf)
    $what = @{
        TaskName  = $task
        Action    = New-ScheduledTaskAction -Execute "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe" `
            -Argument "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$file`" startup $Arguments"
        Principal = New-ScheduledTaskPrincipal -UserId 'S-1-5-18' -LogonType ServiceAccount -RunLevel Highest
        # Without the battery settings Windows skips the task when the charger is out.
        Settings  = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries `
            -ExecutionTimeLimit (New-TimeSpan -Minutes 15)
    }
    if ($AtStartup) { $what.Trigger = New-ScheduledTaskTrigger -AtStartup }
    Register-ScheduledTask @what -Force | Out-Null
}

if ($Do -eq 'startup') {
    # The dry run stays in the project folder and shows its result.
    $gpuinfo = if ($WhatIfPreference) { 'out\gpuinfo.exe' } else { 'gpuinfo.exe' }
    $log = if ($WhatIfPreference) { Join-Path $PSScriptRoot 'out\inteltest-dryrun.txt' }
           else { Join-Path $PSScriptRoot "result-$(Get-Date -Format 'yyyyMMdd-HHmmss').txt" }
    Invoke-Startup
    if ($WhatIfPreference) { Get-Content -LiteralPath $log }
    return
}

$me = New-Object Security.Principal.WindowsPrincipal ([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $WhatIfPreference -and -not $me.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Run this as administrator.'
}
if ($Do -ne 'disarm' -and -not (Test-Path -LiteralPath (Join-Path $PSScriptRoot 'out\gpuinfo.exe'))) {
    throw 'out\gpuinfo.exe is missing. Run build.ps1 first.'
}

switch ($Do) {
    'rehearse' {
        if (-not $PSCmdlet.ShouldProcess($task, 'Run the task once as SYSTEM, without a restart')) { return }
        if (Test-Task) { throw 'The task is armed. Disarm it first.' }
        Install-Task '-Rehearsal'
        Install-BootLog      # only to see that the task can remove it
        $before = Get-Date
        Start-ScheduledTask -TaskName $task
        do {
            Start-Sleep -Seconds 2
            $result = Get-ChildItem $folder -Filter 'result-*.txt' | Where-Object LastWriteTime -gt $before | Select-Object -Last 1
            $done = $result -and (Get-Content -LiteralPath $result.FullName -Tail 1) -eq '--- complete'
        } until ($done -or ((Get-Date) - $before).TotalSeconds -gt 90)
        if ($result) { Get-Content -LiteralPath $result.FullName }
        if (Test-Task) { Remove-Task; throw 'The task did not remove itself. Do not arm it.' }
        if (Test-Path -LiteralPath $autologger) { Remove-BootLog; throw "The task did not remove the boot log. Do not arm it." }
        Get-ChildItem $folder -Filter *.etl | ForEach-Object { "$($_.Name): $([math]::Round($_.Length / 1MB, 1)) MB" }
        if (-not $done) { throw 'The task did not finish. Do not arm it.' }
        Write-Host 'The rehearsal worked, and the task removed itself.' -ForegroundColor Green
    }
    'arm' {
        # An update would keep the Mac busy, with a black screen, just when it should come back.
        if (Test-Path 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\WindowsUpdate\Auto Update\RebootRequired') {
            throw 'Windows Update is waiting for a restart. Restart normally first, then arm again.'
        }
        if (-not $PSCmdlet.ShouldProcess($task, "Restart the Mac $Seconds seconds after the next start through the loader")) { return }
        Install-Task "-Seconds $Seconds" -AtStartup
        if (-not (Test-Task)) { throw 'The task was not installed.' }
        if (-not $NoBootLog) { Install-BootLog }
        Write-Host "Armed: the next start through the loader ends with a restart after $Seconds seconds." -ForegroundColor Green
    }
    'disarm' {
        if (-not $PSCmdlet.ShouldProcess("$task and $folder", 'Remove, and keep the results in out\reports')) { return }
        Remove-Task
        Remove-BootLog
        if (Test-Path -LiteralPath $folder) {
            New-Item -ItemType Directory -Force $reports | Out-Null
            Get-ChildItem $folder | Where-Object Name -match "^result-.*\.txt$|\.etl$" | Copy-Item -Destination $reports -Force
            Remove-Item -LiteralPath $folder -Recurse -Force
        }
        Write-Host 'Removed.' -ForegroundColor Green
    }
}
