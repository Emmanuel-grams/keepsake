# Reads a crash report (Keepsake keeps them in its data folder, under crashes) and says, for each place in Keepsake.exe
# on its stack, which function and line of the source it was.
#
#   .\tools\crash-lines.ps1 "crash 2026-12-04 19.30.12.txt"
#
# It needs the program as it was built for that version, with its line tables: build.ps1 keeps it in
# releases\symbols\Keepsake-<version>.exe (the one people have is stripped of them). Places in Qt or Windows are left
# as they are.
param([Parameter(Mandatory = $true)][string]$Report, [string]$Exe,
    [string]$Tools = $(if ($env:EGBUILDTOOLS) { $env:EGBUILDTOOLS } else { "D:\EGBuildTools" }))
$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot -Parent
$text = Get-Content -LiteralPath $Report -Raw
if (-not $Exe) {
    if ($text -notmatch 'Keepsake (\d+\.\d+\.\d+)') { throw "The report doesn't say which version it was: give -Exe" }
    $Exe = Join-Path $root "releases\symbols\Keepsake-$($Matches[1]).exe"
}
if (-not (Test-Path $Exe)) { throw "There's no $Exe. It's made by build.ps1 for each version it builds." }
$bin = (Get-ChildItem "$Tools\Qt\Tools\mingw*_64\bin\addr2line.exe" | Select-Object -Last 1).DirectoryName
if (-not $bin) { throw "addr2line isn't in $Tools (it comes with MinGW)" }
$base = [Convert]::ToUInt64(((& "$bin\objdump.exe" -p $Exe | Select-String '^ImageBase\s+([0-9a-fA-F]+)').Matches[0].Groups[1].Value), 16)

foreach ($line in ($text -split "`r?`n")) {
    if ($line -match '^(.*?)Keepsake\.exe\+0x([0-9a-fA-F]+)(.*)$') {
        $addr = '0x{0:x}' -f ($base + [Convert]::ToUInt64($Matches[2], 16))
        $where = (& "$bin\addr2line.exe" -f -C -i -p -e $Exe $addr) -join " / "
        "$line  ->  $where"
    } else {
        $line
    }
}
