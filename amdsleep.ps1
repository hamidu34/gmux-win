# Lets the AMD GPU sleep when nothing uses it, if its driver can: sets EnableUlps, which AMD's
# driver package turns off for this GPU (Navi 14). Works after the next restart, in starts on
# Intel and on AMD alike.
#
#   status  show the setting and the GPU's power now
#   on      EnableUlps = 1 (administrator)
#   off     EnableUlps = 0, as AMD delivers it (administrator)
#
# If Windows does not start properly afterwards, run "off" in Safe Mode. -WhatIf changes nothing.
[CmdletBinding(SupportsShouldProcess)]
param([Parameter(Mandatory)][ValidateSet('status', 'on', 'off')][string]$Do)

$ErrorActionPreference = 'Stop'
$class = 'HKLM:\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}'

# The driver key that belongs to this Mac's AMD GPU, by way of the device itself.
$gpu = @(Get-PnpDevice -PresentOnly -InstanceId 'PCI\VEN_1002&DEV_7340&SUBSYS_020F106B*')
if ($gpu.Count -ne 1) { throw "Expected one AMD 5500M of a MacBookPro16,1, found $($gpu.Count)." }
$driver = (Get-PnpDeviceProperty -InstanceId $gpu[0].InstanceId -KeyName DEVPKEY_Device_Driver -WhatIf:$false).Data
$key = Join-Path $class ($driver -split '\\')[-1]
$item = Get-Item -LiteralPath $key
if ($item.GetValue('DriverDesc') -notmatch '5500M') { throw "$key belongs to $($item.GetValue('DriverDesc'))." }
$now = $item.GetValue('EnableUlps')
if ($null -eq $now -or $item.GetValueKind('EnableUlps') -ne 'DWord') { throw 'EnableUlps is missing or is not a number. Nothing changed.' }

if ($Do -ne 'status') {
    $want = [int]($Do -eq 'on')
    if ($now -eq $want) { "EnableUlps is $now already." }
    elseif ($PSCmdlet.ShouldProcess("$($item.GetValue('DriverDesc')), $key", "Change EnableUlps from $now to $want")) {
        Set-ItemProperty -LiteralPath $key -Name EnableUlps -Value $want
        $now = (Get-Item -LiteralPath $key).GetValue('EnableUlps')
        if ($now -ne $want) { throw "EnableUlps is $now, not $want." }
        "EnableUlps changed to $now. Restart to use it."
    }
}
"$($gpu[0].FriendlyName): $($gpu[0].Status), EnableUlps $now"
