# Builds Keepsake into dist\Keepsake.
#   .\build.ps1          the program
#   .\build.ps1 -Test    and runs the tests
#   .\build.ps1 -Installer                       and the installer, into releases\ (Inno Setup 6.6 or later)
#   .\build.ps1 -Installer -Sign <thumbprint>    the program and the installer signed, with a certificate from your own
#                                                certificate store (signtool.exe comes with the Windows SDK)
#   .\build.ps1 -UpdateUrl https://.../update.json  a build that looks for updates there (once a day, if the person lets
#                                                it), believing only what tools\update-key.ps1 signed
#   .\build.ps1 -ReportUrl https://github.com/owner/name/issues/new   where "Report a problem" and crash reports go
#   .\build.ps1 -Portable                        and the portable version, a zip, into releases\
# Uses the same build tools as Freepad (Qt 6.10 and MinGW in D:\EGBuildTools; Freepad's setup.ps1 puts them there).
param([switch]$Test, [switch]$Installer, [switch]$Portable, [string]$Sign, [string]$UpdateUrl = "", [string]$ReportUrl = "",
    [string]$TimeServer = "http://timestamp.digicert.com",
    [string]$Tools = $(if ($env:EGBUILDTOOLS) { $env:EGBUILDTOOLS } else { "D:\EGBuildTools" }))
$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot
function Check($what) { if ($LASTEXITCODE -ne 0) { throw "$what failed ($LASTEXITCODE)" } }
function Protect-File($file) {  # signs it, if there is something to sign with
    if (-not $Sign) { return }
    $tool = Get-Command signtool.exe -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty Source
    if (-not $tool) { $tool = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\signtool.exe" -ErrorAction SilentlyContinue | Sort-Object FullName | Select-Object -Last 1 -ExpandProperty FullName }
    if (-not $tool) { throw "signtool.exe isn't here. It comes with the Windows SDK." }
    & $tool sign /q /sha1 $Sign /fd SHA256 /tr $TimeServer /td SHA256 /d "Keepsake" $file; Check "Signing $file"
}

$qt = Get-ChildItem "$Tools\Qt\6.*\mingw_64\bin\windeployqt.exe" -ErrorAction SilentlyContinue | Sort-Object { [version]$_.Directory.Parent.Parent.Name } | Select-Object -Last 1
if (-not $qt) { throw "Qt isn't in $Tools. Run Freepad's setup.ps1 first." }
$qtDir = $qt.Directory.Parent.FullName
$mingw = (Get-ChildItem "$Tools\Qt\Tools\mingw*_64\bin\g++.exe" | Select-Object -Last 1).DirectoryName
$old = $env:PATH
$env:PATH = "$mingw;$Tools\py\Scripts;$qtDir\bin;$env:SystemRoot\System32;$env:SystemRoot"
try {
    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$qtDir" "-DCMAKE_CXX_COMPILER=$mingw\g++.exe" "-DEGCLIP_UPDATE_URL=$UpdateUrl" "-DEGCLIP_UPDATE_KEY_FILE=$PSScriptRoot\installer\update-key.txt" "-DEGCLIP_REPORT_URL=$ReportUrl" | Out-Null; Check "cmake"
    cmake --build build; Check "The build"
    if ($Test) {
        $env:QT_QPA_PLATFORM = "offscreen"
        $p = Start-Process "build\egcliptests.exe" -ArgumentList "-o", "build\egcliptests.txt,txt" -PassThru -Wait -NoNewWindow
        Remove-Item Env:\QT_QPA_PLATFORM
        Get-Content "build\egcliptests.txt" | Select-String "^FAIL|^PASS|^Totals|   Actual|   Expected|   Loc"
        if ($p.ExitCode -ne 0) { throw "Tests failed; see build\egcliptests.txt" }
    }
    $out = "dist\Keepsake"
    if (Test-Path $out) { Remove-Item -Recurse -Force $out }
    New-Item -ItemType Directory $out | Out-Null
    Copy-Item build\Keepsake.exe $out
    strip "$out\Keepsake.exe"; Check "strip"
    Protect-File "$out\Keepsake.exe"
    # keepsake.exe for terminals, alone in bin\, the folder the installer puts on the PATH
    New-Item -ItemType Directory "$out\bin" | Out-Null
    Copy-Item build\bin\keepsake.exe "$out\bin"
    strip "$out\bin\keepsake.exe"; Check "strip"
    Protect-File "$out\bin\keepsake.exe"
    windeployqt --release --no-translations --no-opengl-sw --no-system-d3d-compiler --compiler-runtime --verbose 0 "$out\Keepsake.exe"; Check "windeployqt"
    # nothing of the network, styles or SVG is used
    foreach ($d in "generic", "networkinformation", "styles", "iconengines", "tls") { if (Test-Path "$out\$d") { Remove-Item -Recurse -Force "$out\$d" } }
    foreach ($d in "Qt6Network.dll", "Qt6Svg.dll") { if (Test-Path "$out\$d") { Remove-Item -Force "$out\$d" } }
    Get-ChildItem "$out\imageformats" -Filter *.dll -ErrorAction SilentlyContinue | Where-Object { $_.Name -notin "qjpeg.dll", "qgif.dll", "qico.dll" } | Remove-Item
    Copy-Item THIRD-PARTY.txt $out
    Copy-Item LICENSE "$out\LICENSE.txt"
    Copy-Item -Recurse licenses $out
    "{0}: {1:N1} MB" -f $out, ((Get-ChildItem -Recurse $out | Measure-Object Length -Sum).Sum / 1MB)
    $version = (Select-String CMakeLists.txt -Pattern 'VERSION (\d+\.\d+\.\d+)').Matches[0].Groups[1].Value
    # the program as built, with its line tables: what tools\crash-lines.ps1 reads a crash report with
    New-Item -ItemType Directory releases\symbols -Force | Out-Null
    Copy-Item build\Keepsake.exe "releases\symbols\Keepsake-$version.exe" -Force
    if ($Portable) {
        # the same files, with "portable" beside the program: it keeps everything in Data, there
        $zip = "releases\Keepsake-$version-portable.zip"
        $stage = "build\portable-zip\Keepsake"
        if (Test-Path build\portable-zip) { Remove-Item -Recurse -Force build\portable-zip }
        New-Item -ItemType Directory $stage | Out-Null
        Copy-Item "$out\*" $stage -Recurse
        Set-Content "$stage\portable" "Keepsake keeps everything in the Data folder beside it while this file is here." -Encoding utf8
        if (Test-Path $zip) { Remove-Item -Force $zip }
        Compress-Archive -Path $stage -DestinationPath $zip -CompressionLevel Optimal
        Get-Item $zip | ForEach-Object { "{0}: {1:N1} MB" -f $_.FullName, ($_.Length / 1MB) }
    }
    if ($Installer) {
        $iscc = @("$env:LOCALAPPDATA\Programs\Inno Setup 7\ISCC.exe", "$env:ProgramFiles\Inno Setup 7\ISCC.exe", "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
        if (-not $iscc) { throw "Inno Setup isn't installed (winget install JRSoftware.InnoSetup)." }
        & $iscc /Qp "/DAppVersion=$version" installer\Keepsake.iss; Check "The installer"
        Protect-File "releases\Keepsake-Setup-$version.exe"
        Get-Item "releases\Keepsake-Setup-$version.exe" | ForEach-Object { "{0}: {1:N1} MB" -f $_.FullName, ($_.Length / 1MB) }
    }
} finally { $env:PATH = $old }
