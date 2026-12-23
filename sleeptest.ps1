# Tests whether the built-in screen comes back after sleep in a start on Intel.
# Puts the Mac to sleep after -After seconds (Esc in the window cancels); wake it after about 20 seconds with a key or the lid, and sign in.
# If you can see the window, press Enter in it. If the screen stays black, wait: after
# -Seconds this script restarts the Mac, which then starts on AMD as usual (without the USB
# stick's loader). SAVE YOUR WORK FIRST. Needs administrator rights. The result goes to
# out\reports\sleep-<time>.txt. -Rehearse does everything except the sleep and the restart.
param([ValidateRange(30, 600)][int]$Seconds = 120, [ValidateRange(0, 300)][int]$After = 10, [switch]$Rehearse)

$ErrorActionPreference = 'Stop'
$reports = Join-Path $PSScriptRoot 'out\reports'
$panel = Join-Path $PSScriptRoot 'out\panel.exe'
$file = Join-Path $reports "sleep-$(Get-Date -Format 'yyyyMMdd-HHmmss')$(if ($Rehearse) { '-rehearsal' }).txt"

if (-not (Test-Path -LiteralPath $panel)) { throw "Missing $panel. Run build.ps1 first." }
& $panel status | Out-Null
if ($LASTEXITCODE -eq 4 -and -not $Rehearse) { throw 'Run this as administrator. Nothing was done.' }
if ($LASTEXITCODE -ne 0 -and -not $Rehearse) {
    throw "The loader's table is not there (panel.exe ended with $LASTEXITCODE), so the screen would stay black. Nothing was done."
}
New-Item -ItemType Directory -Force $reports | Out-Null

# Straight to the disk, because the Mac may be switched off by force.
function Write-Line([string]$Text) {
    $bytes = [Text.Encoding]::UTF8.GetBytes("$(Get-Date -Format 'HH:mm:ss') $Text`r`n")
    $s = New-Object IO.FileStream $file, 'Append', 'Write', 'Read', 4096, 'WriteThrough'
    try { $s.Write($bytes, 0, $bytes.Length); $s.Flush($true) } finally { $s.Dispose() }
    Write-Host $Text
}
function Write-Status([string]$When) { Write-Line "${When}:`r`n$((& $panel status) -join "`r`n")" }

Write-Status 'Before'
$sleepAt = (Get-Date).AddSeconds($After)
while (($left = ($sleepAt - (Get-Date)).TotalSeconds) -gt 0) {
    Write-Host -NoNewline ("`rSave your work. The Mac goes to sleep in {0,3} s. Esc cancels. " -f [int]$left)
    Start-Sleep -Milliseconds 200
    while ([Console]::KeyAvailable) {
        if ([Console]::ReadKey($true).Key -eq 'Escape') { Write-Host ''; Write-Line 'Cancelled. Nothing was done.'; return }
    }
}
Write-Host ''
Write-Line 'Going to sleep.'
if ($Rehearse) { Start-Sleep 3 }
else {
    Add-Type -AssemblyName System.Windows.Forms
    # Returns after the wake.
    if (-not [Windows.Forms.Application]::SetSuspendState('Suspend', $false, $false)) { throw 'Windows refused to sleep. Nothing was done.' }
}
Write-Line "Awake. Restart in $Seconds seconds unless Enter is pressed."

while ([Console]::KeyAvailable) { [void][Console]::ReadKey($true) }     # keys from before
$start = Get-Date
$due = 2, 15            # seconds after the wake at which the state is written down
$seen = $false
while (-not $seen -and ($passed = ((Get-Date) - $start).TotalSeconds) -lt $Seconds) {
    if ($due -and $passed -ge $due[0]) {
        Write-Host ''
        Write-Status "$($due[0]) s after the wake"
        $due = @($due | Select-Object -Skip 1)
    }
    Write-Host -NoNewline ("`rCan you see this? Press Enter. {0,3} s " -f [int]($Seconds - $passed))
    Start-Sleep -Milliseconds 200
    while ([Console]::KeyAvailable) { if ([Console]::ReadKey($true).Key -eq 'Enter') { $seen = $true } }
}
Write-Host ''
Write-Status 'At the end'
if ($seen) { Write-Line 'RESULT: the screen came back. No restart.'; return }
Write-Line 'RESULT: nobody pressed Enter.'
if ($Rehearse) { Write-Line 'Rehearsal: this is where the Mac would restart.'; return }
Write-Line 'Restarting.'
& shutdown.exe /r /f /t 0
