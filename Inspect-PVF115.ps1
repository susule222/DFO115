[CmdletBinding(DefaultParameterSetName='Summary')]
param(
    [string]$ClientDirectory='D:\DNF\client\115US\DFO261006.zip',
    [Parameter(Mandatory,ParameterSetName='Entry')][string]$Entry,
    [Parameter(Mandatory,ParameterSetName='Find')][string]$Find
)
$ErrorActionPreference='Stop'
$pvfut=Get-Item -LiteralPath 'D:\DNF\PVFut\pvfUtility_2022_2026.09.exe'
$extractor=Join-Path $pvfut.DirectoryName 'compat-us100\bundle.py'
$client=(Resolve-Path -LiteralPath $ClientDirectory).Path
$isolation=Join-Path $PSScriptRoot 'build\115us-isolation'
$lib=Join-Path $isolation 'pvfut-libs'
$probe=Join-Path $isolation 'pvf-probe-bin'
$exe=Join-Path $probe 'PvfInterop.dll'
$reader=Join-Path $lib 'PvfCode.Services.dll'
if(!(Test-Path -LiteralPath $reader -PathType Leaf)){
    if((Get-FileHash -LiteralPath $pvfut.FullName -Algorithm SHA256).Hash -ne 'E84F4BF9B10D85FA15F7E659864BE34028B35F56FFB1192F3A69ADB197AA540A'){
        throw 'Expected the verified local PVFut bundle; no other installations were modified'
    }
    if(Test-Path -LiteralPath $lib){throw 'Incomplete library directory; supply a new isolated build workspace'}
    & python -B $extractor $pvfut.FullName $lib | Out-Host
    if($LASTEXITCODE -ne 0){exit $LASTEXITCODE}
}
& dotnet build (Join-Path $PSScriptRoot 'tools\PvfInterop\PvfInterop.csproj') -c Release -o $probe | Out-Host
if($LASTEXITCODE -ne 0){exit $LASTEXITCODE}
$extra=@()
if($PSCmdlet.ParameterSetName -eq 'Entry') { $extra=@('--entry',$Entry) }
if($PSCmdlet.ParameterSetName -eq 'Find') { $extra=@('--find',$Find) }
& dotnet $exe $lib $client @extra
exit $LASTEXITCODE
