# Runs intelpart.ps1 with pretend disks: the "partition" and the "stick" are folders.
$ErrorActionPreference = 'Stop'
$script = Join-Path $PSScriptRoot '..\intelpart.ps1'
$box = Join-Path ([IO.Path]::GetTempPath()) "gmux-win-test-$PID"
$store = "$box\partition"; $letter = $null
foreach ($free in 'Q', 'R', 'V', 'W') { if (-not (Test-Path "${free}:\")) { $letter = $free; break } }
[void](New-Item -ItemType Directory $store, "$box\stick")
& subst.exe "${letter}:" "$box\stick"

$ordinary = '{ebd0a0a2-b9e5-4433-87c0-68b6b72699c7}'
function New-Part($Number, $Size, $Type, $Guid) { [pscustomobject]@{ DiskNumber = 0; PartitionNumber = $Number; Size = $Size; GptType = $Type; Guid = $Guid; AccessPaths = @("vol-$Guid") } }
function Get-CimInstance($ClassName) {
    if ($ClassName -eq 'Win32_ComputerSystem') { return [pscustomobject]@{ Model = $world.Model } }
    [pscustomobject]@{ DeviceID = 'vol-small'; DriveLetter = $null; Label = $world.Label; FileSystem = 'FAT' }
    [pscustomobject]@{ DeviceID = 'vol-stick'; DriveLetter = "${letter}:"; Label = 'X'; FileSystem = $world.Stick }
}
function Get-Partition($DriveLetter, $DiskNumber) {
    if ($DriveLetter -eq 'C') { return New-Part 4 600GB $ordinary 'windows' }
    if ($DriveLetter) { return [pscustomobject]@{ DiskNumber = 1 } }
    New-Part 1 300MB '{c12a7328-f81f-11d2-ba4b-00a0c93ec93b}' 'efi'
    New-Part 4 600GB $ordinary 'windows'
    for ($i = 0; $i -lt $world.Small; $i++) { New-Part (3 + 2 * $i) 476MB $ordinary 'small' }
}
function Get-Disk($Number) { [pscustomobject]@{ BusType = $world.Bus } }
function Add-PartitionAccessPath($DiskNumber, $PartitionNumber, $AccessPath) { Get-ChildItem $store | Move-Item -Destination $AccessPath }
function Remove-PartitionAccessPath($DiskNumber, $PartitionNumber, $AccessPath) { Get-ChildItem $AccessPath | Move-Item -Destination $store }

function Reset-World { $script:world = @{ Model = 'MacBookPro16,1'; Label = 'GPUINTEL'; Stick = 'FAT32'; Bus = 'USB'; Small = 1 }
    Get-ChildItem $store, "$box\stick" | Remove-Item -Recurse -Force }
$bad = 0
function Test-Case([string]$Name, [hashtable]$With, [string]$Expected) {
    $got = try { (& $script @With) -join ' | ' } catch { "error: $($_.Exception.Message)" }
    $ok = $got -like $Expected -and -not (Get-ChildItem "$env:SystemDrive\" -Directory -Filter "gmux-win-mount-$PID")
    if (-not $ok) { $script:bad++ }
    "$(if ($ok) { 'ok  ' } else { 'FAIL' }) $Name$(if (-not $ok) { ": $got" })"
}
function Set-File([string]$Root, [byte[]]$Bytes) { [void](New-Item -ItemType Directory -Force "$Root\EFI\BOOT"); [IO.File]::WriteAllBytes("$Root\EFI\BOOT\BOOTX64.EFI", $Bytes) }

try {
    Reset-World
    Test-Case 'partition: empty at first' @{ Do = 'status' } '*Loader: none'
    Test-Case 'partition: the loader for the driver' @{ Do = 'on'; Screen = 'amd' } '*Loader: amd'
    Test-Case 'partition: is replaced by the one for Intel' @{ Do = 'on' } '*Loader: intel'
    Test-Case 'partition: is found again' @{ Do = 'status' } '*Loader: intel'
    Test-Case 'partition: is removed' @{ Do = 'off' } '*Loader: none'
    Test-Case 'partition: nothing to remove' @{ Do = 'off' } '*Loader: none'
    Set-File $store ([Text.Encoding]::Unicode.GetBytes('old build \GPUREPORT.BIN'))
    Test-Case 'an older build is known' @{ Do = 'status' } '*Loader: older'
    Test-Case 'an older build is replaced' @{ Do = 'on' } '*Loader: intel'
    Set-File $store (1..64)
    Test-Case 'another boot file is reported' @{ Do = 'status' } '*Loader: foreign'
    Test-Case 'another boot file is not replaced' @{ Do = 'on' } 'error: There is a boot file*'
    Test-Case 'another boot file is not removed' @{ Do = 'off' } 'error: There is a boot file*'
    if (([IO.File]::ReadAllBytes("$store\EFI\BOOT\BOOTX64.EFI") -join ' ') -ne ((1..64) -join ' ')) { $bad++; 'FAIL another boot file was changed' }
    Reset-World; $world.Label = 'BACKUP'
    Test-Case 'a partition with another name' @{ Do = 'on' } "error: That partition is 'BACKUP'*"
    if (Get-ChildItem $store) { $bad++; 'FAIL something was written there' }
    Reset-World; $world.Small = 0; Test-Case 'no partition' @{ Do = 'on' } 'error: Found 0 small*'
    Reset-World; $world.Small = 2; Test-Case 'two partitions' @{ Do = 'on' } 'error: Found 2 small*'
    Reset-World; $world.Model = 'MacBookPro15,1'; Test-Case 'another Mac' @{ Do = 'on' } 'error: This is only for*'
    Reset-World
    Test-Case 'stick: the loader for the driver' @{ Do = 'on'; Screen = 'amd'; Drive = $letter } '*Loader: amd'
    Test-Case 'stick: is replaced by the one for Intel' @{ Do = 'on'; Drive = $letter } '*Loader: intel'
    Test-Case 'stick: is removed' @{ Do = 'off'; Drive = $letter } '*Loader: none'
    Set-File "$box\stick" (1..64); Test-Case 'stick: another boot file stays' @{ Do = 'on'; Drive = $letter } 'error: There is a boot file*'
    Reset-World; $world.Stick = 'exFAT'; Test-Case 'stick: must be FAT32' @{ Do = 'on'; Drive = $letter } 'error: The stick must be*'
    Reset-World; $world.Bus = 'NVMe'; Test-Case 'not a stick' @{ Do = 'on'; Drive = $letter } 'error: *is not a USB stick*'
    if (Get-ChildItem "$box\stick") { $bad++; 'FAIL something was written to it' }
} finally {
    & subst.exe "${letter}:" /d
    Remove-Item -LiteralPath $box -Recurse -Force
}
if ($bad) { throw "$bad cases failed" }
'all cases passed'
