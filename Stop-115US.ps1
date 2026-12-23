param([switch]$CheckOnly)
$ErrorActionPreference='Stop'
$receipt=Join-Path $PSScriptRoot 'runtime\active.json'
if(-not (Test-Path -LiteralPath $receipt -PathType Leaf)) {
    throw 'No registered background instance. Stop a manually started instance with Ctrl+C.'
}
$a=Get-Content -LiteralPath $receipt -Raw -Encoding UTF8 | ConvertFrom-Json
$expected=(Resolve-Path -LiteralPath (Join-Path $PSScriptRoot 'build\Release\dfo115us.exe')).Path
$p=Get-Process -Id ([int]$a.pid) -ErrorAction SilentlyContinue
if(-not $p){ Write-Output 'Registered background process is not running'; exit 0 }
if($a.process_started_utc -is [datetime]) { $start=$a.process_started_utc.ToUniversalTime() }
else { $start=[DateTimeOffset]::Parse([string]$a.process_started_utc).UtcDateTime }
$hash=(Get-FileHash -LiteralPath $expected -Algorithm SHA256).Hash
if($p.Path -ne $expected -or $a.executable -ne $expected -or
   [Math]::Abs(($p.StartTime.ToUniversalTime()-$start).TotalMilliseconds) -gt 5 -or
   $hash -ne $a.sha256) { throw 'Runtime identity mismatch; no process stopped' }
$l=@(Get-NetTCPConnection -OwningProcess $p.Id -State Listen -ErrorAction SilentlyContinue)
if($l.Count -ne 1 -or $l[0].LocalAddress -ne '127.0.0.1' -or $l[0].LocalPort -ne $a.loopback_port){
    throw 'Listener identity mismatch; no process stopped'
}
if($CheckOnly){ Write-Output "Verified 115US background process: $($p.Id)"; exit 0 }
Stop-Process -InputObject $p
$p.WaitForExit()
Write-Output "Stopped 115US background process: $($p.Id)"
