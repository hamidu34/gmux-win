# Builds the EFI loaders and tests the finished files against a pretend firmware.
#   gpuselect.efi        leaves the panel on AMD
#   gpuselect-lanes.efi  the same, but sets the Intel port to 4 lanes (test version)
#   gpuselect-intel.efi  gives the panel and the boot picture to Intel for that one boot
#                        (test version)
# Needs the Windows Driver Kit for Microsoft's ACPI compiler. Installs nothing.
. "$PSScriptRoot\..\msvc.ps1"
$out = Join-Path $PSScriptRoot '..\out\loader'
New-Item -ItemType Directory -Force $out | Out-Null

# The panel description becomes part of the loader.
Invoke-Tool cl @('/nologo', '/std:c11', '/W4', '/WX', "/Fo$out\make_vbt.obj", "/Fe$out\make_vbt.exe", "$PSScriptRoot\panel\make_vbt.c")
Invoke-Tool "$out\make_vbt.exe" @("$PSScriptRoot\panel\addw1.vbt", "$out\vbt.h")

# So does the ACPI table. The compiler does not know the name _WDG and says so.
$asl = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\Tools\10.*\x64\ACPIVerify\asl.exe" |
    Sort-Object { [version]$_.Directory.Parent.Parent.Name } | Select-Object -Last 1 -ExpandProperty FullName
if (-not $asl) { throw 'asl.exe was not found. It comes with the Windows Driver Kit.' }
if (Test-Path "$out\panel.aml") { Remove-Item "$out\panel.aml" }
Invoke-Tool $asl @('/nologo', "/Fo=$out\panel.aml", "$PSScriptRoot\acpi\panel.asl")
$bytes = [IO.File]::ReadAllBytes("$out\panel.aml")
Set-Content "$out\panel_aml.h" -Encoding ASCII -Value ('/* Made by build.ps1 from acpi\panel.asl. */',
    "static const unsigned char PanelAml[$($bytes.Length)] = { $(($bytes | ForEach-Object { '0x{0:x2}' -f $_ }) -join ', ') };")
Invoke-Tool cl @('/nologo', '/std:c11', '/W4', '/WX', "/I$out", "/Fo$out\test_acpi.obj", "/Fe$out\test_acpi.exe",
    "$PSScriptRoot\test_acpi.c")
Invoke-Tool "$out\test_acpi.exe" @()

# No C runtime exists in the firmware: no stack cookies, no default libraries.
Invoke-Tool cl @('/nologo', '/c', '/std:c11', '/W4', '/WX', '/O1', '/GS-', '/Zl', "/I$out", "/Fo$out\",
    "$PSScriptRoot\loader.c", "$PSScriptRoot\panel.c", "$PSScriptRoot\report.c", "$PSScriptRoot\gmux_efi.c",
    "$PSScriptRoot\lanes.c", "$PSScriptRoot\switch.c", "$PSScriptRoot\picture.c", "$PSScriptRoot\acpi.c")
Invoke-Tool cl @('/nologo', '/c', '/std:c11', '/W4', '/WX', '/O1', '/GS-', '/Zl', "/I$out", '/DFOUR_LANES',
    "/Fo$out\loader_lanes.obj", "$PSScriptRoot\loader.c")
Invoke-Tool cl @('/nologo', '/c', '/std:c11', '/W4', '/WX', '/O1', '/GS-', '/Zl', "/I$out", '/DPANEL_TO_INTEL',
    "/Fo$out\loader_intel.obj", "$PSScriptRoot\loader.c")
$link = '/nologo', '/SUBSYSTEM:EFI_APPLICATION', '/ENTRY:EfiMain', '/MACHINE:X64', '/NODEFAULTLIB', '/Brepro'
$common = "$out\panel.obj", "$out\report.obj", "$out\gmux_efi.obj"
Invoke-Tool link ($link + "/OUT:$out\gpuselect.efi" + "$out\loader.obj" + $common)
Invoke-Tool link ($link + "/OUT:$out\gpuselect-lanes.efi" + "$out\loader_lanes.obj" + "$out\lanes.obj" + $common)
Invoke-Tool link ($link + "/OUT:$out\gpuselect-intel.efi" + "$out\loader_intel.obj" + "$out\switch.obj" + "$out\picture.obj" + "$out\acpi.obj" + "$out\lanes.obj" + $common)

Invoke-Tool cl @('/nologo', '/std:c11', '/W4', '/WX', "/I$out", "/Fo$out\test_loader.obj", "/Fe$out\test_loader.exe",
    "$PSScriptRoot\test_loader.c")
foreach ($name in 'gpuselect.efi', 'gpuselect-lanes.efi', 'gpuselect-intel.efi') {
    Invoke-Tool "$out\test_loader.exe" @("$out\$name")
}
Write-Host "EFI loaders: gpuselect.efi, gpuselect-lanes.efi and gpuselect-intel.efi in $((Resolve-Path $out).Path)"
