# Runs only from the read-only tool share on a fresh offline Windows Sandbox.
$ErrorActionPreference='Stop'
if($env:USERNAME -ne 'WDAGUtilityAccount' -or $PSScriptRoot -notmatch '^C:\\dfo-probe(?:\\rev-[A-F0-9]{64})?$'){throw 'sandbox replay only'}
$base='C:\dfo-evidence'
$ready=Join-Path $base 'prologue-replay-ready.json'
try{
    if((Test-Path $ready) -or !(Test-Path "$base\prologue-replay.sqlite" -PathType Leaf)){throw 'fresh staged copy required'}
    $exe="$PSScriptRoot\dfo115_native_service.exe"
    if($PSScriptRoot -ne 'C:\dfo-probe' -and $PSScriptRoot -ne "C:\dfo-probe\rev-$((Get-FileHash -LiteralPath $exe).Hash)"){throw 'service revision mismatch'}
    $service=Start-Process -FilePath $exe -ArgumentList '--offline-sandbox-prologue-replay' -PassThru -WindowStyle Hidden -RedirectStandardError "$base\replay-stderr.txt"
    $until=[datetime]::UtcNow.AddSeconds(45)
    while(!(Test-Path -LiteralPath $ready)){
        if($service.HasExited -or [datetime]::UtcNow -gt $until){throw 'replay service did not become ready'}
        Start-Sleep -Milliseconds 250
    }
    $state=Get-Content -LiteralPath $ready -Raw|ConvertFrom-Json
    if(!$state.running -or $state.pid -ne $service.Id -or $state.directory_port -ne 31165 -or $state.game_port -ne 31166){throw 'not the expected replay service'}
    & 'C:\dfo-probe\dfo115_native_directory_live.exe' --offline-sandbox-prologue-replay | Out-Null
    if($LASTEXITCODE -ne 0){throw 'loopback directory self-check failed'}
    & "$PSScriptRoot\Watch-115US-ReplayRoom.ps1" -ServiceId $service.Id
}catch{
    $_.Exception.Message|Set-Content -Encoding UTF8 -LiteralPath "$base\replay-start-error.txt"
    throw
}
