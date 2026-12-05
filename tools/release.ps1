# Puts out a new version of Keepsake, so the copies people have find it and offer to install it.
#
#   .\tools\release.ps1 -Repo owner/name [-Notes "What's new"] [-Sign <thumbprint>] [-Draft] [-NoPublish]
#
# 1. Builds the installer and the portable zip for the version in CMakeLists.txt, as a build that looks for updates at
#    https://github.com/owner/name/releases/latest/download/update.json and sends "Report a problem" to the
#    repository's issues.
# 2. Signs update.json with the release key (tools\update-key.ps1 -New makes it, once).
# 3. Publishes the installer, the portable zip, update.json and update.json.sig as the GitHub release v<version> of that
#    repository, with the GitHub CLI (gh auth login first). The repository has to be public, so Keepsake can download
#    without signing in. It holds Keepsake's source too: the GPL wants it where the program is.
# 4. Writes the manifests for winget (tools\winget.ps1), into releases\winget, for a pull request to winget-pkgs.
#
# -NoPublish stops after 2 (the files are in releases\, to put on any https server instead, with -UpdateUrl).
# -Draft publishes it as a draft: nobody gets it until it's published on GitHub (and winget's manifests wait for that).
#
# The copies already installed find it only if they were built with the same address and key: the first version made
# this way is installed by hand, and every later one comes by itself.
param([Parameter(Mandatory = $true)][string]$Repo, [string]$Notes = "", [string]$Sign, [switch]$Draft, [switch]$NoPublish,
    [string]$License = "GPL-3.0-only")
$ErrorActionPreference = "Stop"
Set-Location (Split-Path $PSScriptRoot -Parent)

if ($Repo -notmatch '^[A-Za-z0-9-]+/[A-Za-z0-9._-]+$') { throw "-Repo: owner/name, as on GitHub" }
$version = (Select-String CMakeLists.txt -Pattern 'VERSION (\d+\.\d+\.\d+)').Matches[0].Groups[1].Value
$tag = "v$version"
$updateUrl = "https://github.com/$Repo/releases/latest/download/update.json"
$setupName = "Keepsake-Setup-$version.exe"
$setupUrl = "https://github.com/$Repo/releases/download/$tag/$setupName"
$zipName = "Keepsake-$version-portable.zip"

if (-not (Test-Path installer\update-key.txt)) { throw "No release key yet: make it once with .\tools\update-key.ps1 -New" }
if (-not $NoPublish) {
    # gh's answer, and whether it said yes. (What it says on stderr, such as "release not found", isn't an error here:
    # with "Stop", Windows PowerShell would make it one.)
    function Ask-Gh {
        $ErrorActionPreference = "Continue"
        $out = & gh @args 2>$null
        return @{ Ok = $LASTEXITCODE -eq 0; Out = "$out".Trim() }
    }
    if (-not (Get-Command gh -ErrorAction SilentlyContinue)) { throw "The GitHub CLI isn't installed (winget install GitHub.cli)" }
    if (-not (Ask-Gh auth status).Ok) { throw "Sign in to GitHub first: gh auth login" }
    $repoView = Ask-Gh repo view $Repo --json visibility --jq .visibility
    if (-not $repoView.Ok) { throw "There's no repository $Repo (or no access to it)" }
    $visibility = $repoView.Out
    if ($visibility -ne "PUBLIC") { throw "$Repo is $($visibility.ToLower()): Keepsake can only download from a public one" }
    if ((Ask-Gh release view $tag --repo $Repo).Ok) { throw "$Repo has a release $tag already. Raise the version in CMakeLists.txt first." }
}

"Keepsake $version, looking for updates at $updateUrl"
$build = @{ Installer = $true; Portable = $true; UpdateUrl = $updateUrl; ReportUrl = "https://github.com/$Repo/issues/new" }
if ($Sign) { $build.Sign = $Sign }
& .\build.ps1 @build
if (-not (Test-Path "releases\$setupName")) { throw "The installer wasn't made" }
if (-not (Test-Path "releases\$zipName")) { throw "The portable zip wasn't made" }
& .\tools\update-key.ps1 -Sign -Setup "releases\$setupName" -Url $setupUrl -Notes $Notes -Version $version

if ($NoPublish) {
    "Ready in releases\: $setupName, $zipName, update.json and update.json.sig"
    return
}
$files = @("releases\$setupName", "releases\$zipName", "releases\update.json", "releases\update.json.sig")
# the notes from a file: Windows PowerShell breaks an argument with quotation marks in it ("dark mode") into pieces
$notesFile = Join-Path (Resolve-Path releases) "notes.md"
[IO.File]::WriteAllText($notesFile, $(if ($Notes) { $Notes } else { "Keepsake $version" }), (New-Object Text.UTF8Encoding $false))
$ghArgs = @("release", "create", $tag) + $files + @("--repo", $Repo, "--title", "Keepsake $version", "--notes-file", $notesFile)
if ($Draft) { $ghArgs += "--draft" }
& gh @ghArgs
if ($LASTEXITCODE -ne 0) { throw "The release couldn't be published" }
"Published: https://github.com/$Repo/releases/tag/$tag"
& .\tools\winget.ps1 -Repo $Repo -Version $version -Setup "releases\$setupName" -License $License -Notes $Notes
if ($Draft) { "winget: send the manifests only after the draft is published on GitHub" }
"winget: open a pull request to https://github.com/microsoft/winget-pkgs with that folder (or: wingetcreate submit <folder>)"
