# Starts panelwatch.exe by itself at every sign-in, so that the brightness keys work in a
# start on Intel. In a start on AMD the program ends by itself after 20 seconds.
#
#   panelsetup.ps1 status    what is set up (needs no administrator)
#   panelsetup.ps1 on        copies the programs to C:\Program Files\gmux-win, makes the
#                            scheduled task and starts it
#   panelsetup.ps1 off       stops the program, removes the task and the folder; the log
#                            moves to out\reports
#
# on and off need administrator rights; with -WhatIf they only say what they would do.
# The programs lie in Program Files because the task runs them with administrator rights,
# and only administrators can change files there.
[CmdletBinding(SupportsShouldProcess)]
param(
    [Parameter(Mandatory)][ValidateSet('on', 'off', 'status')][string]$Do,
    [string]$User = "$env:USERDOMAIN\$env:USERNAME"
)

$ErrorActionPreference = 'Stop'
$folder = Join-Path $env:ProgramFiles 'gmux-win'
$task = 'gmux-win panelwatch'
$programs = 'panelwatch.exe', 'panel.exe'

function Get-Task { Get-ScheduledTask -TaskName $task -TaskPath '\' -ErrorAction SilentlyContinue }

# Ends the program wherever it was started from, and waits until its file is free.
function Stop-Watch {
    if (-not (Get-Process panelwatch -ErrorAction SilentlyContinue)) { return }
    foreach ($panel in (Join-Path $folder 'panel.exe'), (Join-Path $PSScriptRoot 'out\panel.exe')) {
        if (Test-Path -LiteralPath $panel) { & $panel stop | Out-Null; break }
    }
    for ($i = 0; $i -lt 50; $i++) {
        if (-not (Get-Process panelwatch -ErrorAction SilentlyContinue)) { return }
        Start-Sleep -Milliseconds 200
    }
    throw 'panelwatch.exe did not stop.'
}

function Show-Status {
    $t = Get-Task
    if ($t) {
        $i = $t | Get-ScheduledTaskInfo
        "Task: $($t.State), as $($t.Principal.UserId), last start $($i.LastRunTime), last result $($i.LastTaskResult)"
    } else { 'Task: none' }
    "Folder: $(if (Test-Path -LiteralPath $folder) { (Get-ChildItem -LiteralPath $folder).Name -join ', ' } else { 'none' })"
    "Program: $(if ($p = Get-Process panelwatch -ErrorAction SilentlyContinue) { "runs, process $($p.Id -join ', ')" } else { 'does not run' })"
}

if ($Do -eq 'status') { Show-Status; return }
$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole('Administrators')
if (-not $admin -and -not $WhatIfPreference) { throw 'Run this as administrator. Nothing was done.' }

if ($Do -eq 'on') {
    if ((Get-CimInstance Win32_ComputerSystem).Model -ne 'MacBookPro16,1') { throw 'This is only for the MacBookPro16,1. Nothing was done.' }
    foreach ($name in $programs) {
        if (-not (Test-Path -LiteralPath (Join-Path $PSScriptRoot "out\$name"))) { throw "Missing out\$name. Run build.ps1 first." }
    }
    if ($PSCmdlet.ShouldProcess($folder, "copy $($programs -join ' and ')")) {
        Stop-Watch
        New-Item -ItemType Directory -Force $folder | Out-Null
        foreach ($name in $programs) {
            $from = Join-Path $PSScriptRoot "out\$name"
            Copy-Item -LiteralPath $from $folder -Force
            if ((Get-FileHash $from).Hash -ne (Get-FileHash (Join-Path $folder $name)).Hash) { throw "$name was not copied correctly." }
        }
    }
    if ($PSCmdlet.ShouldProcess($task, "make a task that starts panelwatch.exe when $User signs in, with administrator rights")) {
        $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -MultipleInstances IgnoreNew -ExecutionTimeLimit ([TimeSpan]::Zero)
        Register-ScheduledTask -TaskName $task -Force -Settings $settings `
            -Description 'Passes the brightness of Windows on to the gmux while the screen runs on the Intel GPU. Made by gmux-win\panelsetup.ps1.' `
            -Action (New-ScheduledTaskAction -Execute (Join-Path $folder 'panelwatch.exe')) `
            -Trigger (New-ScheduledTaskTrigger -AtLogOn -User $User) `
            -Principal (New-ScheduledTaskPrincipal -UserId $User -LogonType Interactive -RunLevel Highest) | Out-Null
        Start-ScheduledTask -TaskName $task
        Start-Sleep -Seconds 3
    }
} else {
    if ((Get-Task) -and $PSCmdlet.ShouldProcess($task, 'remove the task')) { Unregister-ScheduledTask -TaskName $task -Confirm:$false }
    if ((Test-Path -LiteralPath $folder) -and $PSCmdlet.ShouldProcess($folder, 'stop the program and remove the folder')) {
        Stop-Watch
        $log = Join-Path $folder 'panelwatch.log'
        if (Test-Path -LiteralPath $log) {
            $reports = Join-Path $PSScriptRoot 'out\reports'
            New-Item -ItemType Directory -Force $reports | Out-Null
            Move-Item -LiteralPath $log (Join-Path $reports "panelwatch-$(Get-Date -Format 'yyyyMMdd-HHmmss').log")
        }
        foreach ($name in $programs) { Remove-Item -LiteralPath (Join-Path $folder $name) -ErrorAction SilentlyContinue }
        # Fails if somebody put other files there; those stay.
        if (Get-ChildItem -LiteralPath $folder -Force) { "Other files are in $folder, so it stays." } else { Remove-Item -LiteralPath $folder }
    }
}
Show-Status
