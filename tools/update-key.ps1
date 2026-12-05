# Keepsake's release key: what makes an update believable.
#
#   .\tools\update-key.ps1 -New [-Backup <file.pfx>]
#       Makes the key (ECDSA P-256) in this Windows account's certificate store, writes its public half to
#       installer\update-key.txt (builds with -UpdateUrl carry it), and saves a backup of it: a .pfx file, locked with a
#       password you type (AES-256). Without -Backup, a window asks where it goes. The backup is opened again at once,
#       to be sure it works. Keep it away from this PC (a USB drive, a password manager), and the password apart from it.
#
#   .\tools\update-key.ps1 -Backup <file.pfx>     another backup of the key that's on this PC
#   .\tools\update-key.ps1 -Check <file.pfx>      opens a backup with its password, and says whether it's this key
#   .\tools\update-key.ps1 -Restore <file.pfx>    on another PC: the key from a backup, into this account's store
#
#   .\tools\update-key.ps1 -Sign -Setup releases\Keepsake-Setup-1.2.0.exe -Url https://example.com/Keepsake-Setup-1.2.0.exe [-Notes "What's new"]
#       Writes update.json (the version, the installer's address, size and SHA-256) and update.json.sig (its signature)
#       next to the installer. Put all three where -UpdateUrl points: update.json there, the installer at -Url.
#
# Keepsake believes update.json only with a signature of this key, and installs only an installer of exactly that
# size and SHA-256 (and, when it's signed with a certificate itself, only one signed with the same certificate).
# The key can't be made again: the copies already installed believe only it. Lose it, and they never update again; let
# someone else have it, and they could make those copies install anything.
#
# For trying updates out: -Name and -KeyFile choose another key, -NoBackup makes one without a backup, and -Password
# gives the password instead of asking for it.
param([switch]$New, [string]$Backup, [string]$Check, [string]$Restore, [switch]$NoBackup,
    [switch]$Sign, [string]$Setup, [string]$Url, [string]$Notes = "", [string]$Version,
    [string]$Name = "Keepsake release key", [string]$KeyFile = "$PSScriptRoot\..\installer\update-key.txt",
    [System.Security.SecureString]$Password)
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Core
Add-Type -AssemblyName System.Security
$KeyFile = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($KeyFile)
$subject = "CN=$Name"
$certs = [System.Security.Cryptography.X509Certificates.ECDsaCertificateExtensions]
$sha256 = [System.Security.Cryptography.HashAlgorithmName]::SHA256

function Get-Keys { @(Get-ChildItem Cert:\CurrentUser\My | Where-Object { $_.Subject -eq $subject -and $_.HasPrivateKey }) }

function Find-Key {
    $found = Get-Keys
    if ($found.Count -eq 0) { throw "There's no $Name on this PC. Make it with -New, or bring a backup back with -Restore." }
    if ($found.Count -gt 1) { throw "There's more than one $Name on this PC (certmgr.msc, Personal, Certificates): keep only the one whose public half is in $KeyFile." }
    return $found[0]
}

function Get-PublicHalf($cert) {
    # BCRYPT_ECCKEY_BLOB: magic and length (8 bytes), then X and Y (32 bytes each)
    $blob = $certs::GetECDsaPublicKey($cert).Key.Export([System.Security.Cryptography.CngKeyBlobFormat]::EccPublicBlob)
    return [Convert]::ToBase64String($blob, 8, 64)
}

function Get-Fingerprint([string]$public) {  # to compare keys by eye: the first 16 bytes of the public half's SHA-256
    $hash = [System.Security.Cryptography.SHA256]::Create().ComputeHash([Convert]::FromBase64String($public))
    return ((($hash[0..15] | ForEach-Object { $_.ToString("X2") }) -join "") -replace '(.{4})(?!$)', '$1 ')
}

function Get-Expected {  # the public half builds carry, or the key's on this PC
    if (Test-Path $KeyFile) { return (Get-Content $KeyFile -TotalCount 1).Trim() }
    return Get-PublicHalf (Find-Key)
}

function Resolve-File([string]$file) { $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($file) }

function Select-BackupFile([string]$given) {
    if ($given) { $file = Resolve-File $given }
    else {
        Add-Type -AssemblyName System.Windows.Forms
        $d = New-Object System.Windows.Forms.SaveFileDialog
        $d.Title = "Where to keep the backup of the $Name"
        $d.Filter = "Key backup (*.pfx)|*.pfx"
        $d.FileName = "$Name.pfx"
        $d.InitialDirectory = [Environment]::GetFolderPath("MyDocuments")
        $d.OverwritePrompt = $false
        Write-Host "A window asks where the backup goes (it may be behind this one)."
        if ($d.ShowDialog() -ne [System.Windows.Forms.DialogResult]::OK) { throw "No place was chosen for the backup: nothing was made." }
        $file = $d.FileName
    }
    if (Test-Path $file) { throw "$file is there already. Choose another name, so no backup is overwritten." }
    return $file
}

function Test-Same($a, $b) {
    $pa = [Runtime.InteropServices.Marshal]::SecureStringToBSTR($a)
    $pb = [Runtime.InteropServices.Marshal]::SecureStringToBSTR($b)
    try { return [Runtime.InteropServices.Marshal]::PtrToStringBSTR($pa) -ceq [Runtime.InteropServices.Marshal]::PtrToStringBSTR($pb) }
    finally {
        [Runtime.InteropServices.Marshal]::ZeroFreeBSTR($pa)
        [Runtime.InteropServices.Marshal]::ZeroFreeBSTR($pb)
    }
}

function Read-NewPassword {
    if ($Password) { return $Password }
    Write-Host "The backup is locked with a password. Nobody can open it without it, you neither: keep it in a password"
    Write-Host "manager, or written down apart from the backup."
    for (;;) {
        $a = Read-Host "A password for the backup (12 characters or more)" -AsSecureString
        if ($a.Length -lt 12) { Write-Host "That's shorter than 12 characters. A few words in a row are long and easy to remember."; continue }
        $b = Read-Host "The same password again" -AsSecureString
        if (Test-Same $a $b) { return $a }
        Write-Host "They aren't the same. Once more."
    }
}

function Read-OldPassword {
    if ($Password) { return $Password }
    return Read-Host "The backup's password" -AsSecureString
}

# Opens a backup as another PC would, and makes sure it's the key: the same public half, and a signature that checks out
function Test-Backup([string]$file, $pw, [string]$public) {
    $types = [System.Security.Cryptography.X509Certificates.X509KeyStorageFlags]
    foreach ($flags in @($types::EphemeralKeySet, $types::DefaultKeySet)) {  # (the second: a container that's gone after)
        try { $x = New-Object System.Security.Cryptography.X509Certificates.X509Certificate2 -ArgumentList $file, $pw, $flags }
        catch { throw "The backup didn't open: the password isn't right, or $file isn't a backup of a key." }
        try {
            if ((Get-PublicHalf $x) -ne $public) { throw "This backup holds another key, not the one in $KeyFile." }
            $private = $null
            try { $private = $certs::GetECDsaPrivateKey($x) } catch { continue }
            if (-not $private) { throw "The backup has no private key in it." }
            $data = New-Object byte[] 32
            [System.Security.Cryptography.RandomNumberGenerator]::Create().GetBytes($data)
            $signature = $private.SignData($data, $sha256)
            if (-not $certs::GetECDsaPublicKey($x).VerifyData($data, $signature, $sha256)) { throw "The backup's key doesn't sign as it should." }
            return
        } finally { $x.Reset() }
    }
    throw "The backup's key couldn't be read."
}

function Save-Backup($cert, [string]$file, $pw) {
    Export-PfxCertificate -Cert $cert -FilePath $file -Password $pw -CryptoAlgorithmOption AES256_SHA256 -ChainOption EndEntityCertOnly | Out-Null
    Test-Backup $file $pw (Get-PublicHalf $cert)
}

if ($New) {
    if ((Get-Keys).Count) { throw "There's a $Name on this PC already. Builds made with it would no longer believe updates signed with a new one." }
    if (Test-Path $KeyFile) { throw "$KeyFile names a key already: builds made with it believe only that one. Bring it back with -Restore instead." }
    $file = if ($NoBackup) { $null } else { Select-BackupFile $Backup }
    $pw = if ($file) { Read-NewPassword } else { $null }
    $cert = New-SelfSignedCertificate -Subject $subject -FriendlyName $Name -KeyAlgorithm ECDSA_nistP256 -KeyExportPolicy Exportable `
        -KeyUsage DigitalSignature -Type Custom -CertStoreLocation Cert:\CurrentUser\My -NotAfter (Get-Date).AddYears(99)
    try {
        $public = Get-PublicHalf $cert
        if ($file) { Save-Backup $cert $file $pw }
    } catch {  # nothing half-made is left
        Remove-Item "Cert:\CurrentUser\My\$($cert.Thumbprint)" -DeleteKey -ErrorAction SilentlyContinue
        if ($file -and (Test-Path $file)) { Remove-Item $file }
        throw
    }
    New-Item -ItemType Directory -Force (Split-Path $KeyFile) | Out-Null
    [System.IO.File]::WriteAllText($KeyFile, $public + "`r`n", (New-Object System.Text.UTF8Encoding $false))
    Write-Host ""
    Write-Host "The $Name is made, in this account's certificate store (certmgr.msc, Personal)."
    Write-Host "Its public half is in $KeyFile."
    if ($file) {
        Write-Host "Its backup is $file. It was opened again and works."
        Write-Host "Copy it away from this PC: a USB drive kept safe, a password manager. Keep the password apart from it."
    }
    Write-Host "Fingerprint: $(Get-Fingerprint $public)"
    return
}

if ($Backup) {
    $cert = Find-Key
    $file = Select-BackupFile $Backup
    Save-Backup $cert $file (Read-NewPassword)
    Write-Host "Backed up to $file, and opened again: it works. Fingerprint: $(Get-Fingerprint (Get-PublicHalf $cert))"
    return
}

if ($Check) {
    $file = Resolve-File $Check
    $public = Get-Expected
    Test-Backup $file (Read-OldPassword) $public
    Write-Host "$file opens with that password, and holds the key builds believe. Fingerprint: $(Get-Fingerprint $public)"
    return
}

if ($Restore) {
    if ((Get-Keys).Count) { throw "There's a $Name on this PC already." }
    $file = Resolve-File $Restore
    $pw = Read-OldPassword
    $public = if (Test-Path $KeyFile) { (Get-Content $KeyFile -TotalCount 1).Trim() } else { $null }
    if ($public) { Test-Backup $file $pw $public }
    Import-PfxCertificate -FilePath $file -CertStoreLocation Cert:\CurrentUser\My -Password $pw -Exportable | Out-Null
    $public = Get-PublicHalf (Find-Key)
    if (-not (Test-Path $KeyFile)) { [System.IO.File]::WriteAllText($KeyFile, $public + "`r`n", (New-Object System.Text.UTF8Encoding $false)) }
    Write-Host "The $Name is back on this PC. Fingerprint: $(Get-Fingerprint $public)"
    return
}

if ($Sign) {
    if (-not $Setup -or -not (Test-Path $Setup)) { throw "-Setup: the installer to announce" }
    # https, or this PC itself (for trying it out): Keepsake takes nothing else
    if (-not $Url -or -not ($Url.StartsWith("https://") -or $Url -match '^http://(localhost|127\.0\.0\.1)[:/]')) { throw "-Url: the https address the installer will be at" }
    if (-not $Version) {
        if ((Split-Path $Setup -Leaf) -match '(\d+\.\d+\.\d+)') { $Version = $Matches[1] } else { throw "-Version: the installer's name doesn't say it" }
    }
    $cert = Find-Key
    $public = Get-PublicHalf $cert
    if ((Test-Path $KeyFile) -and ((Get-Content $KeyFile -TotalCount 1).Trim() -ne $public)) { throw "$KeyFile isn't this key's public half" }
    $file = Get-Item $Setup
    $sha = (Get-FileHash $file.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
    $manifest = [ordered]@{ app = "Keepsake"; version = $Version; url = $Url; size = $file.Length; sha256 = $sha; notes = $Notes }
    $json = ($manifest | ConvertTo-Json -Compress)
    $bytes = (New-Object System.Text.UTF8Encoding $false).GetBytes($json)
    $signature = $certs::GetECDsaPrivateKey($cert).SignData($bytes, $sha256)  # r and s, 32 bytes each
    if ($signature.Length -ne 64 -or -not $certs::GetECDsaPublicKey($cert).VerifyData($bytes, $signature, $sha256)) { throw "The signature doesn't check out" }
    $out = $file.DirectoryName
    [System.IO.File]::WriteAllBytes("$out\update.json", $bytes)
    [System.IO.File]::WriteAllText("$out\update.json.sig", [Convert]::ToBase64String($signature), (New-Object System.Text.UTF8Encoding $false))
    "Signed version $Version`: $out\update.json and update.json.sig"
    return
}

Get-Help $MyInvocation.MyCommand.Path
