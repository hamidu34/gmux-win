# Signs the built gmuxctl driver with a new throwaway test certificate, then deletes the
# private key so that nothing else can ever be signed with it.
# Needs no administrator rights and does not make this PC trust the certificate.
$ErrorActionPreference = 'Stop'
$subject = 'CN=gmux-win local test signing'
$out = Join-Path $PSScriptRoot '..\out'
$sys = Join-Path $out 'gmuxctl\gmuxctl.sys'
$cat = Join-Path $out 'gmuxctl\gmuxctl.cat'
$cer = Join-Path $out 'gmux-test.cer'

foreach ($f in $sys, $cat) {
    if (-not (Test-Path -LiteralPath $f)) { throw "Missing $f. Run build.ps1 first." }
}
$signtool = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\10.*\x64\signtool.exe" |
    Sort-Object { [version]$_.Directory.Parent.Name } | Select-Object -Last 1 -ExpandProperty FullName
if (-not $signtool) { throw 'signtool.exe was not found.' }

# The empty basic-constraints extension marks it as an end certificate, not a CA.
$cert = New-SelfSignedCertificate -Type CodeSigningCert -Subject $subject `
    -CertStoreLocation Cert:\CurrentUser\My -KeyExportPolicy NonExportable `
    -HashAlgorithm SHA256 -NotAfter (Get-Date).AddYears(1) -TextExtension '2.5.29.19={text}'
try {
    foreach ($f in $sys, $cat) {
        & $signtool sign /q /fd SHA256 /s My /sha1 $cert.Thumbprint $f
        if ($LASTEXITCODE -ne 0) { throw "Signing $f failed with exit code $LASTEXITCODE" }
    }
    Export-Certificate -Cert $cert -FilePath $cer | Out-Null
}
finally {
    Remove-Item -LiteralPath "Cert:\CurrentUser\My\$($cert.Thumbprint)" -DeleteKey
}
Write-Host "Signed. Certificate $($cert.Thumbprint), private key deleted."
