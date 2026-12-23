[CmdletBinding()]
param([switch]$Detailed,[switch]$SchemaProbe,[switch]$WireProbe,[switch]$ChannelProbe,[switch]$ChannelPreview,[switch]$AlternateLoopback,[switch]$ChannelRoute,[switch]$GamePreface,[switch]$NativeLogin,[ValidateSet('','Good','Bad','Missing')][string]$NativeAuth='',[switch]$NativeEntry,[string]$NativeDatabase='',[switch]$Resident,[switch]$PrologueObserve,[switch]$PrologueReplay)
$ErrorActionPreference='Stop'
if($PrologueReplay){
    if($PrologueObserve -or $NativeDatabase -or $NativeAuth){throw 'Replay takes only the verified saved-role snapshot; no database or identity override'}
    $Resident=$true
    $receipt=Get-Content -Encoding utf8 -LiteralPath (Join-Path $PSScriptRoot 'evidence\prologue-r22-save-copy.json') -Raw|ConvertFrom-Json
    $NativeDatabase=$receipt.copy
}
if($PrologueObserve -and (-not $Resident -or -not $NativeDatabase -or (Split-Path -Leaf $NativeDatabase) -ne 'prologue-lab.sqlite')){
    throw 'PrologueObserve requires Resident and an explicit disposable prologue-lab.sqlite'
}
$stagedDb=if($PrologueReplay){'prologue-replay.sqlite'}elseif($PrologueObserve){'prologue-lab.sqlite'}else{'native-lab.sqlite'}
if($Resident){
    $NativeEntry=$true
    if(-not $NativeDatabase){$NativeDatabase=Join-Path $PSScriptRoot 'runtime\native\native-lab.sqlite'}
    if(-not(Test-Path -LiteralPath $NativeDatabase)){throw 'Resident mode requires preserved local account DB'}
}
if($NativeEntry){$NativeAuth='Good'}
if($NativeLogin -or $NativeAuth){$GamePreface=$true}
if($ChannelRoute -or $GamePreface){$ChannelPreview=$true;$AlternateLoopback=$true}
if($AlternateLoopback -and -not $ChannelPreview){throw 'AlternateLoopback requires ChannelPreview'}
if($ChannelPreview){$ChannelProbe=$true}
$client=(Resolve-Path -LiteralPath 'D:\DNF\client\115US\DFO261006.zip').Path
$exe=(Resolve-Path -LiteralPath (Join-Path $PSScriptRoot 'build\Release\dfo115_firstflight.exe')).Path
$sha=(Get-FileHash -LiteralPath (Join-Path $client 'DFO.exe') -Algorithm SHA256).Hash
if($sha -ne '4CC903FE720A702580B7E10A87BF097278046727E181016E3B0784E56AD57CA0'){
    throw 'This probe is pinned to the observed 2.38.8.22 image'
}
$id=[Guid]::NewGuid().ToString()
$base=Join-Path $PSScriptRoot "build\115us-isolation\firstflight-$id"
$binary=Join-Path $base 'probe'
$out=Join-Path $base 'guest-evidence'
New-Item -Path $binary,$out -ItemType Directory -Force | Out-Null
if($NativeDatabase){
    if(-not $NativeEntry){throw 'Database staging requires NativeEntry'}
    $db=(Resolve-Path -LiteralPath $NativeDatabase).Path
    if(-not $db.StartsWith($PSScriptRoot+'\',[StringComparison]::OrdinalIgnoreCase)){throw 'Only this workspace native lab DB may be staged'}
    if((Test-Path -LiteralPath ($db+'-wal')) -or (Test-Path -LiteralPath ($db+'-journal'))){throw 'Use a closed consistent database backup, not a live database'}
    if($PrologueReplay){
        $audit=& python (Join-Path $PSScriptRoot 'tools\stage_replay_snapshot.py') $out
        if($LASTEXITCODE -ne 0){throw 'Replay copy verification failed'}
        $audit|Set-Content -LiteralPath (Join-Path $base 'save-check.json') -Encoding utf8
    }else{Copy-Item -LiteralPath $db -Destination (Join-Path $out $stagedDb)}
}
Copy-Item -LiteralPath $exe -Destination $binary
$logonExe='dfo115_firstflight.exe'
if($Resident){
    $service=Join-Path $PSScriptRoot 'build\Release\dfo115_native_service.exe'
    Copy-Item -LiteralPath $service -Destination $binary
    $logonExe='dfo115_native_service.exe'
}
$fixture=if($ChannelRoute -or $GamePreface){'evidence\channel-lab-script-type22-tail.txt'}else{'evidence\channel-lab-script.txt'}
if($ChannelProbe){Copy-Item -LiteralPath (Join-Path $PSScriptRoot $fixture) -Destination (Join-Path $binary 'channel-lab-script.txt')}
$mode=if($GamePreface){'--guest-game-preface'}elseif($AlternateLoopback){'--guest-channel-preview-altip'}elseif($ChannelPreview){'--guest-channel-preview'}elseif($ChannelProbe){'--guest-channel'}elseif($WireProbe){'--guest-wire'}elseif($SchemaProbe){'--guest-schema'}elseif($Detailed){'--guest-detail'}else{'--guest-boot'}
if($NativeLogin){$mode='--guest-native-login'}
if($NativeAuth){$mode=switch($NativeAuth){'Good'{'--guest-native-auth'} 'Bad'{'--guest-native-auth-bad'} 'Missing'{'--guest-native-auth-missing'}}}
if($NativeEntry){
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'evidence\native-entry-scenario.txt') -Destination (Join-Path $binary 'entry-lab-scenario.txt')
    $mode='--guest-native-entry'
}
if($Resident){$mode=if($PrologueObserve){'--offline-sandbox-prologue-observe'}else{'--offline-sandbox'}}
$logon="C:\dfo-probe\$logonExe $mode"
if($PrologueReplay){
    $mode='--offline-sandbox-prologue-replay'
    foreach($file in 'tools\Watch-115US-ReplayRoom.ps1','tools\Start-115US-ReplayGuest.ps1','build\Release\dfo115_native_window_state.exe','build\Release\dfo115_native_directory_live.exe'){
        Copy-Item -LiteralPath (Join-Path $PSScriptRoot $file) -Destination $binary
    }
    $logon='powershell.exe -NoProfile -WindowStyle Hidden -ExecutionPolicy Bypass -File C:\dfo-probe\Start-115US-ReplayGuest.ps1'
}
$report=if($PrologueObserve){'prologue-guest-launch.jsonl'}elseif($ChannelPreview){'native-guest-preview.jsonl'}elseif($ChannelProbe){'native-guest-channel.jsonl'}elseif($WireProbe){'native-guest-wire.jsonl'}elseif($SchemaProbe){'native-guest-native9.jsonl'}elseif($Detailed){'native-guest-detail.jsonl'}else{'native-guest.jsonl'}
if($PrologueReplay){$report='prologue-guest-launch.jsonl'}
$config=@"
<Configuration>
  <Networking>Disable</Networking>
  <VGpu>Disable</VGpu>
  <ClipboardRedirection>Disable</ClipboardRedirection>
  <PrinterRedirection>Disable</PrinterRedirection>
  <AudioInput>Disable</AudioInput>
  <VideoInput>Disable</VideoInput>
  <MemoryInMB>4096</MemoryInMB>
  <MappedFolders>
    <MappedFolder><HostFolder>$([System.Security.SecurityElement]::Escape($client))</HostFolder><SandboxFolder>C:\dfo-original</SandboxFolder><ReadOnly>true</ReadOnly></MappedFolder>
    <MappedFolder><HostFolder>$([System.Security.SecurityElement]::Escape($binary))</HostFolder><SandboxFolder>C:\dfo-probe</SandboxFolder><ReadOnly>true</ReadOnly></MappedFolder>
    <MappedFolder><HostFolder>$([System.Security.SecurityElement]::Escape($out))</HostFolder><SandboxFolder>C:\dfo-evidence</SandboxFolder><ReadOnly>false</ReadOnly></MappedFolder>
  </MappedFolders>
  <LogonCommand><Command>$logon</Command></LogonCommand>
</Configuration>
"@
$configPath=Join-Path $base 'offline-firstflight.wsb'
$config | Set-Content -LiteralPath $configPath -Encoding utf8
[xml]$parsed=$config
if($parsed.Configuration.Networking -ne 'Disable' -or @($parsed.Configuration.MappedFolders.MappedFolder | Where-Object ReadOnly -ne 'true').Count -ne 1){
    throw 'Invalid Sandbox template'
}
$result=[pscustomobject]@{
    sandbox_id=$id
    config=$configPath
    guest_receipt=(Join-Path $out $report)
    client_sha256=$sha
    probe_sha256=(Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash
    guest_mode=$mode
    resident_mode=[bool]$Resident
    service_sha256=$(if($Resident){(Get-FileHash -LiteralPath $service).Hash}else{$null})
    client_command=$(if($PrologueObserve -or $PrologueReplay){'C:\dfo-probe\dfo115_firstflight.exe --guest-native-prologue-client'}elseif($Resident){'C:\dfo-probe\dfo115_firstflight.exe --guest-native-service-client'}else{$null})
    database_source=$NativeDatabase
    database_sha256=$(if($NativeDatabase){(Get-FileHash -LiteralPath (Join-Path $out $stagedDb)).Hash}else{$null})
    script_fixture=$(if($ChannelProbe){$fixture}else{$null})
    script_sha256=$(if($ChannelProbe){(Get-FileHash -LiteralPath (Join-Path $PSScriptRoot $fixture) -Algorithm SHA256).Hash}else{$null})
}
$result | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $base 'manifest.json') -Encoding utf8
$result
