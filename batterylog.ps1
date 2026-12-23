# Measures how fast the battery drains, and whether the AMD GPU is asleep (D3). Changes
# nothing and needs no administrator.
#
#   batterylog.ps1                 waits until the charger is out, then measures 15 minutes
#   batterylog.ps1 -NoWait -Minutes 0.5    starts at once, for a try with the charger in
#
#   batterylog.ps1 -AmdWatts       also reads the AMD chip's own power, use and clock. Every
#                                  such reading wakes AMD for about 5 seconds, so the whole
#                                  Mac then takes about 4 W more. HWiNFO may do the same.
#
# It keeps the screen on, so that both runs of a comparison have it on. Leave the Mac alone
# for the first 5 minutes (idle), then use it (use). To compare two starts, keep the picture
# equally bright and do the same things.
# It ends early if the charger goes back in. Results: out\reports\battery-*.csv and .txt
[CmdletBinding()]
param(
    [ValidateRange(0.2, 240)][double]$Minutes = 15,
    [ValidateRange(0, 60)][double]$IdleMinutes = 5,
    [ValidateRange(5, 60)][int]$Every = 10,
    [switch]$NoWait,
    [switch]$AmdWatts
)

$ErrorActionPreference = 'Stop'
Add-Type @'
using System; using System.Runtime.InteropServices;
// The AMD driver's own readings, from its library ADL.
public static class Adl {
    public delegate IntPtr Alloc(int size);
    static readonly Alloc alloc = s => Marshal.AllocCoTaskMem(s);
    static IntPtr context;
    [DllImport("atiadlxx.dll")] static extern int ADL2_Main_Control_Create(Alloc a, int connected, out IntPtr context);
    [DllImport("atiadlxx.dll")] static extern int ADL2_New_QueryPMLogData_Get(IntPtr context, int adapter, int[] data);
    public static bool Open() { try { return ADL2_Main_Control_Create(alloc, 1, out context) == 0; } catch (DllNotFoundException) { return false; } }
    // Sensor 1: core MHz, 8: temperature, 19: activity %, 23: chip power in W. -1: no value.
    public static int[] Read() {
        var data = new int[600]; data[0] = 4 * 513;                 // size, then 256 pairs: supported, value
        if (ADL2_New_QueryPMLogData_Get(context, 0, data) != 0) return new[] { -1, -1, -1, -1 };
        return Array.ConvertAll(new[] { 23, 19, 1, 8 }, s => data[1 + 2 * s] != 0 ? data[2 + 2 * s] : -1);
    }
}
public static class Saver {
    [StructLayout(LayoutKind.Sequential)] struct Status { public byte Ac, Battery, Percent, Saver; public int Life, Full; }
    [DllImport("kernel32.dll")] static extern bool GetSystemPowerStatus(out Status s);
    // Keeps the screen on until this program ends. Changes no setting.
    [DllImport("kernel32.dll")] static extern uint SetThreadExecutionState(uint flags);
    public static bool KeepScreenOn() { return SetThreadExecutionState(0x80000003) != 0; }
    public static bool On() { Status s; return GetSystemPowerStatus(out s) && s.Saver == 1; }
}
'@

function Get-Battery { Get-CimInstance -Namespace root\wmi -ClassName BatteryStatus | Select-Object -First 1 }

$adl = $AmdWatts -and [Adl]::Open()
$amdId = (Get-PnpDevice -PresentOnly -Class Display | Where-Object InstanceId -like 'PCI\VEN_1002*' | Select-Object -First 1).InstanceId
# Windows' own record of the power state, 0 (awake) to 3 (asleep); asking does not wake it.
function Get-AmdState {
    if (-not $amdId) { return -1 }
    [BitConverter]::ToInt32([byte[]](Get-PnpDeviceProperty -InstanceId $amdId -KeyName DEVPKEY_Device_PowerData).Data, 4) - 1
}
$cpu = New-Object Diagnostics.PerformanceCounter 'Processor Information', '% Processor Utility', '_Total'
[void]$cpu.NextValue()
$screen = (Get-PnpDevice -Class Monitor -PresentOnly | ForEach-Object {
        switch -Regex ((Get-PnpDeviceProperty -InstanceId $_.InstanceId -KeyName DEVPKEY_Device_Parent).Data) { 'VEN_8086' { 'Intel' } 'VEN_1002' { 'AMD' } }
    }) -join '+'

if (-not $NoWait) {
    Write-Output "Screen on $screen. Waiting for the charger to be taken out."
    $until = (Get-Date).AddMinutes(60)
    while ((Get-Battery).PowerOnline) {
        if ((Get-Date) -gt $until) { Write-Output 'The charger stayed in for an hour. Nothing measured.'; return }
        Start-Sleep -Seconds 3
    }
    Start-Sleep -Seconds 20     # the first values after that are not settled
}

if (-not [Saver]::KeepScreenOn()) { Write-Output 'The screen may switch itself off.' }
$folder = Join-Path $PSScriptRoot 'out\reports'
New-Item -ItemType Directory -Force $folder | Out-Null
$file = Join-Path $folder "battery-$(Get-Date -Format 'yyyyMMdd-HHmmss')-screen-on-$screen"
$start = Get-Date
$end = 'the time was up'
$rows = New-Object Collections.Generic.List[object]
do {
    $b = Get-Battery
    if ($b.PowerOnline -and -not $NoWait) { $end = 'the charger went back in'; break }
    $amd = if ($adl) { [Adl]::Read() } else { -1, -1, -1, -1 }
    $passed = ((Get-Date) - $start).TotalMinutes
    $row = [pscustomobject]@{
        Time = Get-Date -Format 'HH:mm:ss'; Minute = [math]::Round($passed, 2); Phase = if ($passed -lt $IdleMinutes) { 'idle' } else { 'use' }
        BatteryW = [math]::Round($b.DischargeRate / 1000, 2); LeftmWh = $b.RemainingCapacity
        AmdState = Get-AmdState; AmdW = $amd[0]; AmdPercent = $amd[1]; AmdMHz = $amd[2]; AmdC = $amd[3]; CpuPercent = [math]::Round($cpu.NextValue(), 1)
        Brightness = (Get-CimInstance -Namespace root\wmi -ClassName WmiMonitorBrightness -ErrorAction SilentlyContinue | Select-Object -First 1).CurrentBrightness
        Saver = [Saver]::On()
    }
    $rows.Add($row)
    $row | Export-Csv -LiteralPath "$file.csv" -Append -NoTypeInformation
    Start-Sleep -Seconds $Every
} while (((Get-Date) - $start).TotalMinutes -lt $Minutes)

$text = @("Screen on $screen, started $($start.ToString('yyyy-MM-dd HH:mm:ss')), ended because $end")
$full = (Get-CimInstance -Namespace root\wmi -ClassName BatteryFullChargedCapacity | Select-Object -First 1).FullChargedCapacity
foreach ($part in $rows | Group-Object Phase) {
    $g = $part.Group
    $hours = ($g[-1].Minute - $g[0].Minute) / 60
    # Two measures of the same thing: the reported rate, and what is gone from the battery.
    $rate = ($g | Measure-Object BatteryW -Average).Average
    $used = if ($hours -gt 0) { ($g[0].LeftmWh - $g[-1].LeftmWh) / 1000 / $hours } else { 0 }
    $gpu = $g | Where-Object AmdW -ge 0
    $text += '{0,-4} {1,5:n1} min: whole Mac {2:n1} W by rate, {3:n1} W by charge used; AMD asleep in {4:p0} of the readings{5}; CPU {6:n0}%; saver on {7:p0} of the time; full battery would last {8}' -f `
        $part.Name, ($hours * 60), $rate, $used, (@($g | Where-Object AmdState -eq 3).Count / $g.Count),
        $(if ($gpu) { ' (woken by reading its chip: {0:n1} W at {1:n0}% use)' -f ($gpu | Measure-Object AmdW -Average).Average, ($gpu | Measure-Object AmdPercent -Average).Average }),
        ($g | Measure-Object CpuPercent -Average).Average,
        (@($g | Where-Object Saver).Count / $g.Count), $(if ($rate -gt 0) { '{0:n1} h' -f ($full / 1000 / $rate) } else { 'unknown' })
}
$text | Set-Content -LiteralPath "$file.txt" -Encoding UTF8
$text
