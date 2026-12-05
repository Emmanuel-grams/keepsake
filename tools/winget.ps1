# Writes Keepsake's manifests for the Windows Package Manager (winget), for a version already published on GitHub, so
# "winget install EG.Keepsake" can find it once they're in Microsoft's list (github.com/microsoft/winget-pkgs).
#
#   .\tools\winget.ps1 -Repo owner/name [-Version 1.1.0] [-Setup releases\Keepsake-Setup-1.1.0.exe] [-License Freeware]
#
# The manifests go to releases\winget\manifests\e\EG\Keepsake\<version>\, laid out as in winget-pkgs, and are checked
# with "winget validate". release.ps1 runs this after publishing. Sending them to Microsoft is left to a person: a pull
# request to winget-pkgs with that folder (or "wingetcreate submit <folder>"). Their checks download the installer
# from the release and install it in a clean Windows, so the release has to be published (not a draft) first.
param([Parameter(Mandatory = $true)][string]$Repo, [string]$Version, [string]$Setup, [string]$License = "Freeware",
    [string]$Notes = "")
$ErrorActionPreference = "Stop"
Set-Location (Split-Path $PSScriptRoot -Parent)

if ($Repo -notmatch '^([A-Za-z0-9-]+)/[A-Za-z0-9._-]+$') { throw "-Repo: owner/name, as on GitHub" }
$owner = $Matches[1]
if (-not $Version) { $Version = (Select-String CMakeLists.txt -Pattern 'VERSION (\d+\.\d+\.\d+)').Matches[0].Groups[1].Value }
if (-not $Setup) { $Setup = "releases\Keepsake-Setup-$Version.exe" }
if (-not (Test-Path $Setup)) { throw "There's no ${Setup}: build it first (.\build.ps1 -Installer)" }

$id = "$owner.Keepsake"  # as the owner's other packages: Emmanuel-grams.Downstream
$schema = "1.10.0"
# the installer's AppId (installer\Keepsake.iss), as Windows lists it under Apps
$guid = (Select-String installer\Keepsake.iss -Pattern '#define AppGuid "(\{[0-9A-F-]+\})"').Matches[0].Groups[1].Value
if (-not $guid) { throw "No AppGuid in installer\Keepsake.iss" }
$productCode = "${guid}_is1"
$url = "https://github.com/$Repo/releases/download/v$Version/$(Split-Path $Setup -Leaf)"
$sha = (Get-FileHash $Setup -Algorithm SHA256).Hash
$date = (Get-Item $Setup).LastWriteTime.ToString("yyyy-MM-dd")
$out = "releases\winget\manifests\$($owner.Substring(0, 1).ToLower())\$owner\Keepsake\$Version"
if (Test-Path $out) { Remove-Item -Recurse -Force $out }
New-Item -ItemType Directory $out -Force | Out-Null

function Write-Manifest($name, $kind, [string[]]$lines) {
    $text = "# yaml-language-server: `$schema=https://aka.ms/winget-manifest.$kind.$schema.schema.json`n`n" + ($lines -join "`n") + "`n"
    [IO.File]::WriteAllText((Join-Path (Resolve-Path $out) $name), $text, (New-Object Text.UTF8Encoding $false))
}

Write-Manifest "$id.yaml" "version" @(
    "PackageIdentifier: $id"
    "PackageVersion: $Version"
    "DefaultLocale: en-US"
    "ManifestType: version"
    "ManifestVersion: $schema")

# one installer, two ways: for this Windows account (no administrator), or for everyone on the PC (it asks Windows for
# an administrator itself). winget's own switches for Inno Setup make it quiet: /VERYSILENT /SUPPRESSMSGBOXES /NORESTART
Write-Manifest "$id.installer.yaml" "installer" @(
    "PackageIdentifier: $id"
    "PackageVersion: $Version"
    "Platform:"
    "- Windows.Desktop"
    "MinimumOSVersion: 10.0.17763.0"
    "InstallerType: inno"
    "InstallModes:"
    "- interactive"
    "- silent"
    "- silentWithProgress"
    "UpgradeBehavior: install"
    "Commands:"
    "- keepsake"
    "FileExtensions:"
    "- keepsake"
    "ProductCode: '$productCode'"
    "ReleaseDate: $date"
    "AppsAndFeaturesEntries:"
    "- DisplayName: Keepsake"
    "  Publisher: EG"
    "  DisplayVersion: $Version"
    "  ProductCode: '$productCode'"
    "Installers:"
    "- Architecture: x64"
    "  Scope: user"
    "  InstallerUrl: $url"
    "  InstallerSha256: $sha"
    "  InstallerSwitches:"
    "    Custom: /CURRENTUSER"
    "- Architecture: x64"
    "  Scope: machine"
    "  InstallerUrl: $url"
    "  InstallerSha256: $sha"
    "  InstallerSwitches:"
    "    Custom: /ALLUSERS"
    "  ElevationRequirement: elevatesSelf"
    "ManifestType: installer"
    "ManifestVersion: $schema")

$locale = @(
    "PackageIdentifier: $id"
    "PackageVersion: $Version"
    "PackageLocale: en-US"
    "Publisher: $owner"
    "PublisherUrl: https://github.com/$owner"
    "PublisherSupportUrl: https://github.com/$Repo/issues"
    "PrivacyUrl: https://github.com/$Repo/blob/HEAD/PRIVACY.md"
    "PackageName: Keepsake"
    "PackageUrl: https://github.com/$Repo"
    "License: $License"
    "LicenseUrl: https://github.com/$Repo/blob/HEAD/LICENSE"
    "ShortDescription: Everything you copy, kept and encrypted on your PC."
    "Description: |-"
    "  Keepsake is a clipboard history for Windows. Press Win+Alt+V in any app, find what you copied, and press Enter"
    "  to paste it where you were. It keeps text, links, pictures, files and colours, copies text from the screen, and"
    "  keeps everything encrypted on your PC: nothing you copy is ever sent anywhere. What password managers mark as private is never"
    "  kept, and what looks like a password is hidden."
    "Moniker: keepsake"
    "Tags:"
    "- clipboard"
    "- clipboard-history"
    "- clipboard-manager"
    "- encryption"
    "- ocr"
    "- privacy"
    "- productivity")
if ($Notes) { $locale += "ReleaseNotes: |-"; $locale += ($Notes -split "`r?`n" | ForEach-Object { "  $_" }) }
$locale += @(
    "ReleaseNotesUrl: https://github.com/$Repo/releases/tag/v$Version"
    "ManifestType: defaultLocale"
    "ManifestVersion: $schema")
Write-Manifest "$id.locale.en-US.yaml" "defaultLocale" $locale

if (Get-Command winget -ErrorAction SilentlyContinue) {
    winget validate --manifest $out --disable-interactivity
    if ($LASTEXITCODE -ne 0) { throw "winget doesn't accept the manifests in $out" }
}
"winget manifests: $out"
