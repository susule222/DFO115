param([ValidateRange(1,65535)][int]$Port = 11580)
$ErrorActionPreference='Stop'
$exe=Join-Path $PSScriptRoot 'build\Release\dfo115us.exe'
if(-not (Test-Path -LiteralPath $exe -PathType Leaf)) { throw 'Run Build-115US.ps1 first' }
& $exe --runtime (Join-Path $PSScriptRoot 'runtime') --port $Port
exit $LASTEXITCODE
