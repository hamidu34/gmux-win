# Reverses install.ps1: removes the driver and the test certificate, and turns test
# mode off again. Run it as administrator, then restart Windows.
# Add -WhatIf to see the steps without changing anything.
[CmdletBinding(SupportsShouldProcess)]
param()

$ErrorActionPreference = 'Stop'
$subject  = 'CN=gmux-win local test signing'
$state    = Join-Path $PSScriptRoot '..\out\install-state.json'
$problems = @()

$me = New-Object Security.Principal.WindowsPrincipal ([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $WhatIfPreference -and -not $me.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Run this as administrator.'
}

# 1. Driver. Windows renamed our INF to oemNN.inf, so find it by its content.
$packages = @(Get-ChildItem "$env:windir\INF\oem*.inf" |
    Where-Object { Select-String -LiteralPath $_.FullName -SimpleMatch 'gmuxro.sys', 'gmuxctl.sys' -Quiet })
if (-not $packages) { Write-Host 'No gmux-win driver is installed.' }
foreach ($p in $packages) {
    if ($PSCmdlet.ShouldProcess($p.Name, 'Remove the gmux-win driver')) {
        & pnputil.exe /delete-driver $p.Name /uninstall /force
        # 3010 means that it worked and a restart is needed.
        if ($LASTEXITCODE -notin 0, 3010) { $problems += "pnputil could not remove $($p.Name) (exit code $LASTEXITCODE)" }
    }
}
if ($packages -and $PSCmdlet.ShouldProcess('Devices', "Rescan, so that Apple's own driver comes back")) {
    & pnputil.exe /scan-devices
}

# 2. Certificate, matched by its exact name.
foreach ($store in 'LocalMachine\Root', 'LocalMachine\TrustedPublisher', 'CurrentUser\My') {
    foreach ($c in @(Get-ChildItem "Cert:\$store" | Where-Object Subject -eq $subject)) {
        if ($PSCmdlet.ShouldProcess($store, "Remove test certificate $($c.Thumbprint)")) {
            try { Remove-Item -LiteralPath "Cert:\$store\$($c.Thumbprint)" }
            catch { $problems += "Certificate in ${store}: $($_.Exception.Message)" }
        }
    }
}

# 3. Test mode, unless it was already on before install.ps1.
$wasOn = (Test-Path -LiteralPath $state) -and
         (Get-Content -LiteralPath $state -Raw | ConvertFrom-Json).TestModeWasOn
if ($wasOn) {
    Write-Host 'Test mode was already on before install.ps1, so it stays on.'
}
elseif ($PSCmdlet.ShouldProcess('Windows boot settings', 'Turn off test mode (bcdedit /set testsigning off)')) {
    & bcdedit.exe /set testsigning off
    if ($LASTEXITCODE -ne 0) { $problems += "bcdedit could not turn off test mode (exit code $LASTEXITCODE)" }
}

Write-Host ''
if ($problems) {
    $problems | ForEach-Object { Write-Warning $_ }
    throw 'Some steps failed. Restart Windows and run undo.ps1 again.'
}
if (-not $WhatIfPreference) {
    if (Test-Path -LiteralPath $state) { Remove-Item -LiteralPath $state }
    Write-Host 'Done. Restart Windows to finish.' -ForegroundColor Green
}
