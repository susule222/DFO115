param([ValidateSet('Release','Debug')][string]$Configuration = 'Release')
$ErrorActionPreference='Stop'
$base=$PSScriptRoot
$cmake=(Get-Command cmake.exe -ErrorAction SilentlyContinue).Source
if(-not $cmake) {
    $vswhere=Join-Path ([Environment]::GetEnvironmentVariable('ProgramFiles(x86)')) 'Microsoft Visual Studio\Installer\vswhere.exe'
    if(Test-Path -LiteralPath $vswhere) {
        $vs=& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if($vs) {
            $bundled=Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
            if(Test-Path -LiteralPath $bundled) { $cmake=$bundled }
        }
    }
}
if(-not $cmake) { throw 'CMake and MSVC Windows Build Tools are required' }
$build=Join-Path $base 'build'
& $cmake -S $base -B $build -A x64
if($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cmake --build $build --config $Configuration --parallel
exit $LASTEXITCODE
