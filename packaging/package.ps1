# Build three offline installers. The target machines supply the Evergreen
# WebView2 Runtime. No downloads or registry changes are made by this script.
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $BuildDir,
    [Parameter(Mandatory)] [string] $OutDir,
    [Parameter(Mandatory)] [string] $NsisDir
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$build = (Get-Item -LiteralPath $BuildDir).FullName
$compiler = (Get-Item -LiteralPath (Join-Path $NsisDir 'makensis.exe')).FullName
$output = [IO.Directory]::CreateDirectory($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutDir)).FullName
$project = Get-Content -LiteralPath (Join-Path $root 'CMakeLists.txt') -Raw
if ($project -notmatch 'project\(\s*ClassWindow\s+VERSION\s+(\d+\.\d+\.\d+)\s') {
    throw 'Missing ClassWindow version in CMakeLists.txt'
}
$version = $Matches[1]
$script = Join-Path $PSScriptRoot 'installer.nsi'
foreach ($role in 'Server', 'Teacher', 'Classroom') {
    $target = Join-Path $output "ClassWindow-$role-Setup.exe"
    & $compiler '/V2' '/WX' '/INPUTCHARSET' 'UTF8' "/DROLE=$role" "/DBUILD=$build" "/DROOT=$root" "/DOUTPUT=$target" "/DVERSION=$version" $script
    if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $target -PathType Leaf)) {
        throw "makensis failed for $role (exit $LASTEXITCODE)"
    }
    Get-FileHash -LiteralPath $target -Algorithm SHA256
}
