# Windows PowerShell 5.1 / PowerShell 7. Never imports a certificate by default.
[CmdletBinding(SupportsShouldProcess=$true, ConfirmImpact='High')]
param(
    [Parameter(Mandatory=$true)][string] $Certificate,
    [Parameter(Mandatory=$true)][string] $Fingerprint,
    [switch] $Install
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$expected = ($Fingerprint -replace '[\s:-]','').ToUpperInvariant()
if ($expected -notmatch '^[A-F0-9]{64}$') { throw 'Enter the 64-digit CA_SHA256 from the server console.' }
$path = (Get-Item -LiteralPath $Certificate -ErrorAction Stop).FullName
$cert = [System.Security.Cryptography.X509Certificates.X509Certificate2]::new($path)
$sha = [Security.Cryptography.SHA256]::Create()
try {
    $hash = [BitConverter]::ToString($sha.ComputeHash($cert.RawData)).Replace('-','')
    if ($expected -cne $hash) { throw 'CA_SHA256 mismatch. Do not install this certificate.' }
    if ($cert.HasPrivateKey -or $cert.Subject -notmatch '^CN=ClassWindow LAN [0-9.]+$' -or
        $cert.Subject -ne $cert.Issuer -or $cert.NotBefore -gt (Get-Date) -or $cert.NotAfter -lt (Get-Date)) {
        throw 'Unexpected or expired ClassWindow CA.'
    }
    Write-Output "Verified $($cert.Subject) CA_SHA256=$hash"
    if ($Install -and $PSCmdlet.ShouldProcess("CurrentUser\Root", "Trust $($cert.Subject) $hash")) {
        $store = [Security.Cryptography.X509Certificates.X509Store]::new('Root','CurrentUser')
        try {
            $store.Open('ReadWrite')
            $store.Add($cert)
            Write-Output "Trusted for the current Windows user. Thumbprint=$($cert.Thumbprint)"
        } finally { $store.Close() }
    }
} finally { $sha.Dispose(); $cert.Dispose() }

