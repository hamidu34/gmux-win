# Builds and runs the simulator tests, then builds the apps and, if the WDK is installed,
# the drivers: gmuxro (read-only, out\driver) and gmuxctl (brightness and wake-up,
# out\gmuxctl). It signs and installs nothing.
. "$PSScriptRoot\msvc.ps1"
$root = $PSScriptRoot
$out  = Join-Path $root 'out'
New-Item -ItemType Directory -Force $out | Out-Null

Write-Host '== Simulator tests'
foreach ($test in 'test_protocol', 'test_panel') {
    Invoke-Tool cl @('/nologo', '/W4', '/WX', "/Fo$out\", "/Fe$out\$test.exe", "$root\test\$test.c")
    Invoke-Tool "$out\$test.exe" @()
}

Write-Host '== Status app'
Invoke-Tool cl @('/nologo', '/W4', '/WX', '/O2', "/Fo$out\", "/Fe$out\gmuxstat.exe", "$root\app\gmuxstat.c", 'cfgmgr32.lib')

Invoke-Tool cl @('/nologo', '/W4', '/WX', '/wd4201', '/O2', "/Fo$out\", "/Fe$out\gpuinfo.exe", "$root\app\gpuinfo.c", 'dxgi.lib', 'd3d11.lib', 'user32.lib')
Invoke-Tool cl @('/nologo', '/W4', '/WX', '/wd4201', '/O2', "/Fo$out\", "/Fe$out\etldump.exe", "$root\app\etldump.c")

Invoke-Tool cl @('/nologo', '/W4', '/WX', '/O2', "/Fo$out\", "/Fe$out\panel.exe", "$root\app\panel.c")
Invoke-Tool cl @('/nologo', '/W4', '/WX', '/O2', '/DWATCH', "/Fo$out\panelwatch.obj", "/Fe$out\panelwatch.exe", "$root\app\panel.c",
    'powrprof.lib', 'user32.lib', '/link', '/SUBSYSTEM:WINDOWS', '/ENTRY:wWinMainCRTStartup')

Write-Host '== Drivers'
$kit = "${env:ProgramFiles(x86)}\Windows Kits\10"
$ver = Get-ChildItem "$kit\Include" -Directory |
    Where-Object { Test-Path "$($_.FullName)\km\ntddk.h" } |
    Sort-Object { [version]$_.Name } | Select-Object -Last 1 -ExpandProperty Name
if (-not $ver) {
    Write-Warning 'Drivers NOT built: the Windows Driver Kit (WDK) is not installed.'
    exit 0
}

$wdf = '1.15'   # Must match KmdfLibraryVersion in the .inf files.
foreach ($name in 'gmuxro', 'gmuxctl') {
    $pkg = Join-Path $out $(if ($name -eq 'gmuxro') { 'driver' } else { $name })
    New-Item -ItemType Directory -Force $pkg | Out-Null

    Invoke-Tool cl @('/nologo', '/c', '/X', '/kernel', '/W4', '/WX', '/O2', '/Zi', '/GS', "/Fo$out\", "/Fd$out\$name.pdb",
        '/D_AMD64_', '/DAMD64', '/D_WIN64', '/D_WIN32_WINNT=0x0A00', '/DWINVER=0x0A00', '/DNTDDI_VERSION=0x0A000004',
        '/DKMDF_VERSION_MAJOR=1', '/DKMDF_VERSION_MINOR=15',
        '/external:W0', "/external:I$kit\Include\$ver\km", "/external:I$kit\Include\$ver\km\crt",
        "/external:I$kit\Include\$ver\shared", "/external:I$kit\Include\wdf\kmdf\$wdf",
        "$root\driver\$name.c")

    Invoke-Tool link @('/nologo', '/DRIVER', '/SUBSYSTEM:NATIVE,10.00', '/MACHINE:X64', '/ENTRY:FxDriverEntry',
        '/NODEFAULTLIB', '/RELEASE', '/DEBUG', "/OUT:$pkg\$name.sys", "/PDB:$out\$name.sys.pdb",
        "/LIBPATH:$kit\Lib\$ver\km\x64", "/LIBPATH:$kit\Lib\wdf\kmdf\x64\$wdf",
        "$out\$name.obj", 'ntoskrnl.lib', 'hal.lib', 'wmilib.lib', 'BufferOverflowFastFailK.lib',
        'WdfLdr.lib', 'WdfDriverEntry.lib')

    Copy-Item "$root\driver\$name.inf" $pkg -Force
    Invoke-Tool "$kit\Tools\$ver\x64\infverif.exe" @('/w', "$pkg\$name.inf")
    Invoke-Tool "$kit\bin\$ver\x86\Inf2Cat.exe" @("/driver:$pkg", '/os:10_X64', '/uselocaltime')
    Write-Host "Unsigned driver package: $pkg"
}
