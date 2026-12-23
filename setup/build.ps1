# Builds the setup program into one file, out\gmux-win-setup.exe, with everything it needs inside.
# Run loader\build.ps1 and build.ps1 first. Uses the C# compiler that is part of Windows.
#   out\gmux-win-setup.exe           asks for administrator rights
#   out\gmux-win-setup-preview.exe   the same window with a pretend Mac; changes nothing
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$out = Join-Path $root 'out'
$net = "$env:windir\Microsoft.NET\Framework64\v4.0.30319"
$payload = 'intelpart.ps1', 'panelsetup.ps1', 'inteltest.ps1', 'out\panel.exe', 'out\panelwatch.exe', 'out\gpuinfo.exe',
    'out\loader\gpuselect.efi', 'out\loader\gpuselect-intel.efi'
foreach ($file in $payload) { if (-not (Test-Path "$root\$file")) { throw "Missing $file. Run loader\build.ps1 and build.ps1 first." } }

$common = '/nologo', '/warnaserror', '/warn:4', '/optimize', '/platform:x64', "/lib:$net\WPF", '/r:WindowsBase.dll', '/r:PresentationCore.dll',
    '/r:PresentationFramework.dll', '/r:System.Xaml.dll', '/r:System.Management.dll', "/win32icon:$PSScriptRoot\gmux-win.ico"
$code = 'Guide.cs', 'Mac.cs', 'PretendMac.cs', 'Window.cs' | ForEach-Object { "$PSScriptRoot\$_" }
function Invoke-Csc([string[]]$Arguments) { & "$net\csc.exe" @Arguments; if ($LASTEXITCODE) { throw 'The C# compiler failed.' } }

$inside = $payload | ForEach-Object { "/resource:$root\$_,payload/$($_ -replace '\\', '/')" }
Invoke-Csc ($common + '/target:exe' + "/out:$out\test_setup.exe" + $inside + $code + "$PSScriptRoot\test_setup.cs")
# The random clicks run beside the rest, in ten parts of forty walks.
$parts = @("`"$out\setup-pages`"") + (0..9 | ForEach-Object { "walks $(40 * $_ + 1) $(40 * $_ + 40)" })
$tests = foreach ($arguments in $parts) {
    $log = "$out\test-setup-$(($arguments -split ' ')[1] -replace '\W').txt"
    $p = Start-Process "$out\test_setup.exe" $arguments -PassThru -NoNewWindow -RedirectStandardOutput $log
    [void]$p.Handle         # or the exit code gets lost
    @{ Process = $p; Log = $log }
}
foreach ($t in $tests) { $t.Process.WaitForExit(); Get-Content -LiteralPath $t.Log }
if ($tests | Where-Object { $_.Process.ExitCode }) { throw 'The test of the setup failed.' }
Invoke-Csc ($common + '/target:winexe' + "/win32manifest:$PSScriptRoot\requireAdministrator.manifest" + "/out:$out\gmux-win-setup.exe" + $inside + $code + "$PSScriptRoot\Program.cs")
Invoke-Csc ($common + '/target:winexe' + '/define:PREVIEW' + "/win32manifest:$PSScriptRoot\asInvoker.manifest" + "/out:$out\gmux-win-setup-preview.exe" + $code + "$PSScriptRoot\Program.cs")
Get-Item "$out\gmux-win-setup*.exe" | ForEach-Object { "$($_.Name): $([math]::Round($_.Length / 1KB)) KB" }
