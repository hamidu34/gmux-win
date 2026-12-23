# Puts the loader where Apple's Option menu finds it: on a small partition of the internal disk,
# or on a USB stick. The partition is made by hand in macOS, with Disk Utility: "Add Partition",
# name GPUINTEL, MS-DOS (FAT), 500 MB. The EFI partition, macOS, C: and the normal start stay as
# they are.
#
#   intelpart.ps1 status               what there is
#   intelpart.ps1 on                   puts the loader there that gives the screen to Intel
#   intelpart.ps1 on -Screen amd       the one that only makes the Intel GPU visible, for
#                                      installing the Intel driver
#   intelpart.ps1 off                  removes the loader
#   ... -Drive E                       uses the USB stick E: (FAT32) instead of the partition
#
# It never formats anything, and leaves a boot file alone that is not one of these loaders.
# Needs administrator rights, except with -Try, which only finds the place. Windows does not
# always open a new partition by itself, so the script opens it in an empty folder for the
# moment and closes it again. It gives it no drive letter.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidateSet('status', 'on', 'off')][string]$Do,
    [ValidateSet('intel', 'amd')][string]$Screen = 'intel',
    [ValidatePattern('^[D-Zd-z]$')][string]$Drive,
    [switch]$Try
)

$ErrorActionPreference = 'Stop'
# The storage commands do not see the line above, and would go on after an error.
$PSDefaultParameterValues = @{ '*:ErrorAction' = 'Stop' }
$label = 'GPUINTEL'
$loaders = [ordered]@{ intel = 'gpuselect-intel.efi'; amd = 'gpuselect.efi' }
function Get-Loader([string]$For) { Join-Path $PSScriptRoot "out\loader\$($loaders[$For])" }
function Get-Text([string]$Path) { [Convert]::ToBase64String([IO.File]::ReadAllBytes($Path)) }

if ((Get-CimInstance Win32_ComputerSystem).Model -ne 'MacBookPro16,1') { throw 'This is only for the MacBookPro16,1. Nothing was done.' }

if ($Drive) {
    $part = Get-Partition -DriveLetter $Drive
    if ((Get-Disk -Number $part.DiskNumber).BusType -ne 'USB') { throw "${Drive}: is not a USB stick. Nothing was done." }
    "Stick: ${Drive}:"
} else {
    # The only ordinary partition of up to 1 GB on the disk of C: (so never the EFI partition).
    $main = Get-Partition -DriveLetter C
    $found = @(Get-Partition -DiskNumber $main.DiskNumber | Where-Object {
            $_.GptType -eq '{ebd0a0a2-b9e5-4433-87c0-68b6b72699c7}' -and $_.Size -le 1GB -and $_.Guid -ne $main.Guid })
    if ($found.Count -ne 1) { throw "Found $($found.Count) small partitions on the internal disk instead of 1. Nothing was done." }
    $part = $found[0]
    "Partition: number $($part.PartitionNumber), $([math]::Round($part.Size / 1MB)) MB"
}
if ($Try) { return }

# The pretend commands of the test need no rights.
if ((Get-Command Add-PartitionAccessPath).Source -eq 'Storage' -and
    -not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole('Administrators')) {
    throw 'Run this as administrator. Nothing was done.'
}
if ($Do -eq 'on' -and -not (Test-Path -LiteralPath (Get-Loader $Screen))) { throw "Missing $(Get-Loader $Screen). Run loader\build.ps1 first." }

# Which of the loaders a file is: intel, amd, "older" for another build, or "foreign".
function Get-Kind([string]$Path) {
    if (-not [IO.File]::Exists($Path)) { return 'none' }
    foreach ($name in $loaders.Keys) {
        if ((Test-Path -LiteralPath (Get-Loader $name)) -and (Get-Text $Path) -eq (Get-Text (Get-Loader $name))) { return $name }
    }
    # All of them have the name of their report inside.
    if ((New-Object IO.FileInfo $Path).Length -lt 1MB -and
        [Text.Encoding]::Unicode.GetString([IO.File]::ReadAllBytes($Path)).Contains('\GPUREPORT.BIN')) { return 'older' }
    'foreign'
}

function Invoke-Work([string]$Root) {
    $file = "$Root\EFI\BOOT\BOOTX64.EFI"
    $kind = Get-Kind $file
    if ($Do -ne 'status' -and $kind -eq 'foreign') { throw 'There is a boot file of something else (EFI\BOOT\BOOTX64.EFI). Nothing was changed.' }
    if ($Do -eq 'on') {
        [void][IO.Directory]::CreateDirectory((Split-Path $file))
        $bytes = [IO.File]::ReadAllBytes((Get-Loader $Screen))
        $s = New-Object IO.FileStream $file, 'Create', 'Write', 'None', 4096, 'WriteThrough'
        try { $s.Write($bytes, 0, $bytes.Length); $s.Flush($true) } finally { $s.Dispose() }
        $kind = Get-Kind $file
        if ($kind -ne $Screen) { throw 'The loader was not copied correctly.' }
    } elseif ($Do -eq 'off' -and $kind -ne 'none') {
        [IO.File]::Delete($file)
        $kind = Get-Kind $file
    }
    "Loader: $kind"
}

if ($Drive) {
    $v = Get-CimInstance Win32_Volume | Where-Object DriveLetter -eq "${Drive}:"
    if ($v.FileSystem -ne 'FAT32') { throw "The stick must be formatted as FAT32; it is '$($v.FileSystem)'. Nothing was done." }
    Invoke-Work "${Drive}:"
    return
}

$mount = Join-Path $env:SystemDrive "gmux-win-mount-$PID"
$where = @{ DiskNumber = $part.DiskNumber; PartitionNumber = $part.PartitionNumber; AccessPath = "$mount\" }
[void](New-Item -ItemType Directory $mount)
$open = $false
try {
    Add-PartitionAccessPath @where
    $open = $true
    # Win32_Volume, because Get-Volume can still have the state from before.
    for ($i = 0; $i -lt 50; $i++) {
        $v = Get-CimInstance Win32_Volume | Where-Object { $part.AccessPaths -contains $_.DeviceID }
        if ($v.FileSystem) { break }
        Start-Sleep -Milliseconds 200
    }
    if ($v.Label -ne $label -or $v.FileSystem -notlike 'FAT*') { throw "That partition is '$($v.Label)' with '$($v.FileSystem)', not $label with FAT. Nothing was written." }
    Invoke-Work $mount
} finally {
    if ($open) { Remove-PartitionAccessPath @where }
    # Not -Recurse: if the partition were still open there, that would delete its files.
    [IO.Directory]::Delete($mount)
}
