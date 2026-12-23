# One read-only watcher per offline replay service, not per login.
param([Parameter(Mandatory)][int]$ServiceId)
$ErrorActionPreference='Stop'
if($env:USERNAME -ne 'WDAGUtilityAccount' -or $ServiceId -le 0){throw 'sandbox replay only'}
$base='C:\dfo-evidence'
$readyFile=Join-Path $base 'prologue-replay-ready.json'
$pending=Join-Path $base 'prologue-room-pending.json'
$clients=Join-Path $base 'prologue-resident-client.jsonl'
$log=Join-Path $base "replay-room-watch-$ServiceId.jsonl"
function Note($event,$details){[ordered]@{utc=[DateTime]::UtcNow.ToString('o');event=$event;data=$details}|ConvertTo-Json -Compress -Depth 4|Add-Content -LiteralPath $log}
function Read-Current($file){
    try{Get-Content -Raw -LiteralPath $file -ErrorAction Stop|ConvertFrom-Json -ErrorAction Stop}
    catch{return $null} # The server can withdraw a request during a read.
}
function Scope($b){
    if(!$b -or $b.service_pid -ne $ServiceId -or $b.route -ne 7115 -or $b.map -ne 53127 -or
       $b.name -cne 'LabSlayer9' -or $b.session -le 0 -or $b.role -le 0 -or $b.revision -le 0){return $null}
    return "$ServiceId-$([uint32]$b.session)-$([int64]$b.role)-$([int64]$b.revision)"
}
function Current-Client {
    try{$last=Get-Content -LiteralPath $clients -Tail 1 -ErrorAction Stop|ConvertFrom-Json -ErrorAction Stop}
    catch{return $null}
    if(!$last -or $last.event -ne 'client_started' -or $last.service_directory_port -ne 31165){return $null}
    $client=Get-Process -Id $last.pid -ErrorAction SilentlyContinue
    if(!$client -or $client.Path -notlike 'C:\dfo-boot-native9-*\DFO.exe'){return $null}
    $connections=@(Get-NetTCPConnection -State Established -RemoteAddress '127.0.0.2' -RemotePort 31166 -OwningProcess $client.Id -ErrorAction SilentlyContinue)
    if($connections.Count -eq 1){return $client.Id}
}
$owner=Get-Process -Id $ServiceId
if($PSScriptRoot -notmatch '^C:\\dfo-probe(?:\\rev-[A-F0-9]{64})?$' -or $owner.Path -ne "$PSScriptRoot\dfo115_native_service.exe"){throw 'not the staged service'}
$ownerHash=(Get-FileHash -LiteralPath $owner.Path).Hash
if($PSScriptRoot -ne 'C:\dfo-probe' -and $PSScriptRoot -ne "C:\dfo-probe\rev-$ownerHash"){throw 'service revision mismatch'}
[ordered]@{utc=[datetime]::UtcNow.ToString('o');event='armed';data=$ServiceId;service_sha256=$ownerHash}|ConvertTo-Json -Compress|Add-Content -LiteralPath $log
$published=$null
$previous=$null
while(!$owner.HasExited){
    Start-Sleep -Milliseconds 350
    $ready=Read-Current $readyFile
    if(!$ready){continue}
    if(!$ready.running -or $ready.pid -ne $ServiceId -or $ready.game_port -ne 31166){break}
    if(!(Test-Path -LiteralPath $pending)){continue}
    $binding=Read-Current $pending
    $key=Scope $binding
    if(!$key -or $key -eq $published){continue}
    $ticket=Join-Path $base "release-53127-$key.flag"
    if((Test-Path -LiteralPath $ticket) -or (Test-Path -LiteralPath "$ticket.consumed")){continue}
    $clientId=Current-Client
    if(!$clientId){continue}
    $probe=& 'C:\dfo-probe\dfo115_native_window_state.exe' "$clientId" --prologue-stage 2>&1
    if($LASTEXITCODE){if($previous -ne 'unavailable'){Note 'probe-unavailable' "$probe";$previous='unavailable'};continue}
    $stage=Read-Current (Join-Path $base 'prologue-stage-probe.json')
    if(!$stage){continue}
    $snapshot=$stage|ConvertTo-Json -Compress
    if($snapshot -ne $previous){Note 'probe' $stage;$previous=$snapshot}
    if($stage.pid -ne $clientId -or !$stage.read_only -or $stage.pending_kind -ne 3 -or !$stage.stage_member_verified -or
       !$stage.bound_dungeon_present -or $stage.selected_dungeon -ne 7115 -or $stage.room_count -ne 4 -or
       !$stage.four_room_slots_present -or !$stage.same_binding){continue}
    if((Current-Client) -ne $clientId -or (Scope (Read-Current $pending)) -ne $key){continue}
    $tmp=Join-Path $base ("replay-room-"+[guid]::NewGuid()+'.tmp')
    [IO.File]::WriteAllText($tmp,"$ServiceId $($binding.session) $($binding.role) $($binding.revision)")
    [IO.File]::Move($tmp,$ticket)
    $published=$key
    Note 'ticket-published' @{session=$binding.session;role=$binding.role;revision=$binding.revision;client=$clientId}
}
Note 'service-ended' $ServiceId
