# Build from a short local path even when the source tree is under OneDrive.
# Toolchain prerequisites are described in docs/BUILD.md.
[CmdletBinding()]
param(
    [string] $BuildDir = "$env:TEMP\classwindow-release",
    [string] $Kit = "$env:TEMP\classwindow-kit",
    [string] $OutDir = (Join-Path (Split-Path -Parent $PSScriptRoot) 'output'),
    [string] $Python = 'python.exe',
    [switch] $Offline,
    [switch] $MediaTests
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$source = Split-Path -Parent $PSScriptRoot
$build = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($BuildDir)
$kitRoot = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Kit)
$output = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutDir)
$pythonPath = (Get-Command $Python -CommandType Application | Select-Object -First 1).Source
function Invoke-ClassWindowTool([string] $Program, [string[]] $ToolArgs) {
    & $Program @ToolArgs
    if ($LASTEXITCODE -ne 0) { throw "$Program exited with $LASTEXITCODE" }
}
function Get-ClassWindowArchive($Url,$Name,$Hash) {
    $path = Join-Path $kitRoot $Name
    if (!(Test-Path -LiteralPath $path)) {
        if ($Offline) { throw "Missing offline archive $path" }
        Invoke-ClassWindowTool 'curl.exe' @('-fsSL','--retry','3','--proto','=https','--proto-redir','=https','-o',$path,$Url)
    }
    if ((Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -ne $Hash) {
        throw "Hash mismatch for $path"
    }
    Invoke-ClassWindowTool 'tar.exe' @('-xf',$path,'-C',$kitRoot)
}
$null = [IO.Directory]::CreateDirectory($kitRoot)
$null = [IO.Directory]::CreateDirectory($output)
Push-Location -LiteralPath $kitRoot
try {
    $base = 'https://repo.msys2.org/mingw/ucrt64'
    $ssl = 'mingw-w64-ucrt-x86_64-openssl-3.6.5-1-any.pkg.tar.zst'
    $sql = 'mingw-w64-ucrt-x86_64-sqlite3-3.54.1-1-any.pkg.tar.zst'
    Get-ClassWindowArchive "$base/$ssl" $ssl '773E021EBAD83F14B5C103DB467411E8FF064663E1C7E7F730E2BE72F4117064'
    Get-ClassWindowArchive "$base/$sql" $sql '78DD93BDCC858B051CCD695395284C4A3F4147D54B1D67F54BC85696F45A90C2'
    Get-ClassWindowArchive 'https://downloads.sourceforge.net/project/nsis/NSIS%203/3.13/nsis-3.13.zip' 'nsis.zip' 'BA63DFFC4410EE89193E1CB5A41989991BD77C61068DA17E3156D136B7B0B3D8'
    $fakeTests = if ($MediaTests) { 'ON' } else { 'OFF' }
    Invoke-ClassWindowTool 'cmake.exe' @('-S',$source,'-B',$build,'-G','Ninja',
        '-DCMAKE_BUILD_TYPE=Release',"-DCW_DEPS:PATH=$kitRoot\ucrt64", "-DPython3_EXECUTABLE:FILEPATH=$pythonPath",
        "-DCLASSWINDOW_FAKE_MEDIA_TEST=$fakeTests",'-DCLASSWINDOW_BUILD_SERVER=ON','-DCLASSWINDOW_BUILD_TESTS=ON','-DCLASSWINDOW_BUILD_DESKTOP=ON')
    Invoke-ClassWindowTool 'cmake.exe' @('--build',$build,'-j','4')
    Invoke-ClassWindowTool 'ctest.exe' @('--test-dir',$build,'--output-on-failure','-j','2')
    if ($MediaTests) {
        Invoke-ClassWindowTool $pythonPath @('-X','utf8',"$source\tests\devices.py")
        Invoke-ClassWindowTool $pythonPath @('-X','utf8',"$source\tests\media.py","$build\ClassWindow-Server.exe")
    }
    & "$source\packaging\package.ps1" -BuildDir $build -OutDir $output -NsisDir "$kitRoot\nsis-3.13"
    Invoke-ClassWindowTool $pythonPath @('-X','utf8',"$source\packaging\verify.py",$build,$output)
    Copy-Item -LiteralPath "$PSScriptRoot\Trust-ClassWindow.ps1" -Destination $output -Force
} finally { Pop-Location }

