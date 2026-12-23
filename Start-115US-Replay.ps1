[CmdletBinding()]
param([guid]$SandboxId=[guid]::Empty,[switch]$LaunchClient)
$ErrorActionPreference='Stop'
function Sandboxes {
    $state=wsb list --raw|ConvertFrom-Json
    if($LASTEXITCODE -or !$state.PSObject.Properties['WindowsSandboxEnvironments']){throw 'cannot list sandbox instances'}
    foreach($item in $state.WindowsSandboxEnvironments){$item.Id}
}
function Viewer([string]$id){
    $viewers=@(Get-CimInstance Win32_Process -Filter "Name='WindowsSandboxRemoteSession.exe'"|Where-Object {$_.CommandLine -like "*$id*"})
    foreach($v in $viewers){
        $proc=Get-Process -Id $v.ProcessId -ErrorAction SilentlyContinue
        if($proc -and $proc.MainWindowHandle -ne 0 -and $proc.Responding){$proc.Id}
    }
}
$active=@(Sandboxes)
if($SandboxId -eq [guid]::Empty){
    if($active.Count){throw 'A sandbox is already running. Specify the current replay -SandboxId; no new instance started.'}
    $m=& "$PSScriptRoot\New-115US-NativeSandboxConfig.ps1" -PrologueReplay
    $id=$m.sandbox_id
    $xml=Get-Content -Raw -Encoding utf8 -LiteralPath $m.config
    $cfg=([xml]$xml).Configuration
    if($cfg.Networking -ne 'Disable' -or $cfg.ClipboardRedirection -ne 'Disable' -or
       $cfg.MappedFolders.MappedFolder.Count -ne 3 -or $cfg.MappedFolders.MappedFolder[0].ReadOnly -ne 'true' -or
       $cfg.MappedFolders.MappedFolder[1].ReadOnly -ne 'true' -or $cfg.MappedFolders.MappedFolder[2].SandboxFolder -ne 'C:\dfo-evidence'){
        throw 'unsafe sandbox configuration'
    }
    Write-Host "Starting 115US offline replay: $id"
    wsb start --id $id --config $xml --raw|Out-Host
    if($LASTEXITCODE){throw 'sandbox failed to start'}
}else{
    $id=$SandboxId.ToString()
    if($id -notin $active){throw 'specified replay sandbox is not running'}
    $m=Get-Content -Raw -Encoding utf8 -LiteralPath "$PSScriptRoot\build\115us-isolation\firstflight-$id\manifest.json"|ConvertFrom-Json
}
$root=Join-Path $PSScriptRoot "build\115us-isolation\firstflight-$id"
$d=Join-Path $root 'guest-evidence'
$serviceDir=Join-Path $root 'probe'
if($m.versioned_service -eq $true){
    if($m.service_sha256 -cnotmatch '^[0-9A-F]{64}$'){throw 'bad versioned service name'}
    $serviceDir=Join-Path $serviceDir "rev-$($m.service_sha256)"
}
if($m.sandbox_id -ne $id -or $m.guest_mode -ne '--offline-sandbox-prologue-replay' -or
   $m.guest_receipt -ne "$d\prologue-guest-launch.jsonl" -or
   $m.client_command -ne 'C:\dfo-probe\dfo115_firstflight.exe --guest-native-prologue-client' -or
   (Get-FileHash "$serviceDir\dfo115_native_service.exe").Hash -ne $m.service_sha256 -or
   (Get-FileHash "$root\probe\dfo115_firstflight.exe").Hash -ne $m.probe_sha256){throw 'not the expected staged replay'}
if(!@(Viewer $id).Count){
    # A piped wsb connect can keep its stdout open in the viewer. Wait only on
    # the short-lived CLI, not on the interactive Sandbox window it creates.
    $cli=Start-Process -FilePath (Get-Command wsb.exe).Source -ArgumentList @('connect','--id',$id,'--raw') -WindowStyle Hidden -PassThru
    if(!$cli.WaitForExit(15000) -or $cli.ExitCode -ne 0){throw "viewer connection failed for $id"}
}
$until=[datetime]::UtcNow.AddSeconds(100)
do {
    if(Test-Path "$d\replay-start-error.txt"){throw (Get-Content "$d\replay-start-error.txt" -Raw)}
    if(Test-Path "$d\prologue-replay-ready.json"){
        $r=Get-Content "$d\prologue-replay-ready.json" -Raw|ConvertFrom-Json
        if(!$r.running -or $r.directory_port -ne 31165 -or $r.game_port -ne 31166){throw 'unexpected resident state'}
        $watch="$d\replay-room-watch-$($r.pid).jsonl"
        if((Test-Path $watch) -and (Test-Path "$d\replay-directory-live.json")){
            $first=Get-Content $watch -TotalCount 1|ConvertFrom-Json
            $probe=Get-Content "$d\replay-directory-live.json" -Raw|ConvertFrom-Json
            $display=@(Viewer $id)
            $last=Get-Content $watch -Tail 1|ConvertFrom-Json
            if($first.event -eq 'armed' -and $first.data -eq $r.pid -and $display.Count -eq 1 -and
               (!$m.versioned_service -or $first.service_sha256 -eq $m.service_sha256) -and $last.event -ne 'service-ended' -and
               $probe.success -and $probe.endpoint -eq '127.0.0.1:31165' -and $probe.received_frame_count -eq 3){break}
        }
    }
    if([datetime]::UtcNow -gt $until){throw "Sandbox $id not ready; inspect $d. Do not start a second sandbox."}
    Start-Sleep -Milliseconds 500
}while($true)
[pscustomobject]@{sandbox_id=$id;service_pid=$r.pid;viewer_pid=$display[0];directory_probe=$probe.success;role='LabSlayer9';guest_evidence=$d}
if($LaunchClient){
    $journal="$d\prologue-resident-client.jsonl"
    if((Test-Path $journal) -and (Get-Content $journal -Tail 1|ConvertFrom-Json).event -ne 'client_finished'){
        throw 'previous test client has no exit receipt'
    }
    if(Test-Path "$d\finish-prologue-client.flag"){throw 'client stop request is still pending'}
    wsb exec --id $id --command $m.client_command --run-as ExistingLogin --raw
    if($LASTEXITCODE){throw "guest client launch failed for $id"}
}
