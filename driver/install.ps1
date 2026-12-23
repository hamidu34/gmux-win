# NOT NEEDED for the loader, and never tried on a real Mac: it is a fallback that turns on
# Windows test mode.
#
# Installs the signed gmux control driver, gmuxctl. Run it as administrator, twice:
#   1st run: restore point, trust the test certificate, turn on Windows test mode.
#   (restart Windows)
#   2nd run: install the driver and print what the gmux reports.
# It never restarts the PC itself. undo.ps1 reverses everything.
# Add -WhatIf to see the steps without changing anything.
[CmdletBinding(SupportsShouldProcess)]
param([switch]$NoRestorePoint)

$ErrorActionPreference = 'Stop'
$out   = Join-Path $PSScriptRoot '..\out'
$sys   = Join-Path $out 'gmuxctl\gmuxctl.sys'
$cat   = Join-Path $out 'gmuxctl\gmuxctl.cat'
$inf   = Join-Path $out 'gmuxctl\gmuxctl.inf'
$cer   = Join-Path $out 'gmux-test.cer'
$stat  = Join-Path $out 'gmuxstat.exe'
$state = Join-Path $out 'install-state.json'

$me = New-Object Security.Principal.WindowsPrincipal ([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $WhatIfPreference -and -not $me.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Run this as administrator.'
}

# Check everything before changing anything.
foreach ($f in $sys, $cat, $inf, $cer, $stat) {
    if (-not (Test-Path -LiteralPath $f)) { throw "Missing $f. Run build.ps1 and sign.ps1 first." }
}
$gmux = Get-PnpDevice -PresentOnly | Where-Object InstanceId -like 'ACPI\APP000B\*'
if (-not $gmux) { throw 'This PC has no Apple gmux (ACPI\APP000B).' }

$cert = New-Object Security.Cryptography.X509Certificates.X509Certificate2 $cer
foreach ($f in $sys, $cat) {
    $sig = Get-AuthenticodeSignature -LiteralPath $f
    if ($sig.Status -eq 'HashMismatch' -or $sig.SignerCertificate.Thumbprint -ne $cert.Thumbprint) {
        throw "$f is not signed with gmux-test.cer. Run sign.ps1 again."
    }
}
$devcon = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\Tools\10.*\x64\devcon.exe" |
    Sort-Object { [version]$_.Directory.Parent.Name } | Select-Object -Last 1 -ExpandProperty FullName
if (-not $devcon) { throw 'devcon.exe was not found. It comes with the Windows Driver Kit.' }

$testMode = (Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control').SystemStartOptions -match 'TESTSIGNING'

if (-not (Test-Path -LiteralPath $state) -and -not $NoRestorePoint -and
    $PSCmdlet.ShouldProcess('Windows', 'Create a System Restore point')) {
    Checkpoint-Computer -Description 'Before gmux-win test driver' -RestorePointType MODIFY_SETTINGS
    # Windows skips a new point if there is one from the last 24 hours, so look.
    $last = Get-ComputerRestorePoint | Sort-Object SequenceNumber | Select-Object -Last 1
    $when = if ($last) { [Management.ManagementDateTimeConverter]::ToDateTime($last.CreationTime) }
    if (-not $last -or $when -lt (Get-Date).AddHours(-25)) {
        throw 'No recent restore point exists. Nothing was changed. Use -NoRestorePoint to go on without one.'
    }
    Write-Host "Restore point: '$($last.Description)' from $when"
}

# Remember the old setting, so that undo.ps1 puts back what was there.
if (-not (Test-Path -LiteralPath $state) -and $PSCmdlet.ShouldProcess($state, 'Record the current test mode setting')) {
    @{ TestModeWasOn = [bool]$testMode } | ConvertTo-Json | Set-Content -LiteralPath $state -Encoding ASCII
}

foreach ($store in 'Root', 'TrustedPublisher') {
    if (-not (Test-Path "Cert:\LocalMachine\$store\$($cert.Thumbprint)") -and
        $PSCmdlet.ShouldProcess("LocalMachine\$store", "Trust test certificate $($cert.Thumbprint)")) {
        Import-Certificate -FilePath $cer -CertStoreLocation "Cert:\LocalMachine\$store" | Out-Null
        Write-Host "Certificate added to $store."
    }
}

if (-not $testMode) {
    if ($PSCmdlet.ShouldProcess('Windows boot settings', 'Turn on test mode (bcdedit /set testsigning on)')) {
        & bcdedit.exe /set testsigning on
        if ($LASTEXITCODE -ne 0) { throw "bcdedit failed with exit code $LASTEXITCODE. Run undo.ps1 to clean up." }
        Write-Host ''
        Write-Host 'First part done. Save your work, restart Windows, then run install.ps1 again.' -ForegroundColor Green
        return
    }
    if (-not $WhatIfPreference) { return }
}

if ($PSCmdlet.ShouldProcess($gmux.InstanceId, 'Install the gmux control driver')) {
    # devcon forces our driver; otherwise Windows may keep Apple's null driver.
    & $devcon update $inf 'ACPI\APP000B'
    if ($LASTEXITCODE -gt 1) { throw "devcon failed with exit code $LASTEXITCODE. Run undo.ps1 to go back." }

    $code = (Get-PnpDeviceProperty -InstanceId $gmux.InstanceId -KeyName DEVPKEY_Device_ProblemCode).Data
    if ($code) { throw "Windows installed the driver but it did not start (problem code $code). Run undo.ps1 to go back." }

    Write-Host ''
    & $stat | Tee-Object -FilePath (Join-Path $out 'gmux-reading.txt')
}
