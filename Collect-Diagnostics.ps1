param([string]$ModDirectory=$PSScriptRoot,[string]$OutputDirectory='')
$ErrorActionPreference='Stop'
# Explicit local export. No network, screenshots, dumps, raw log text, arbitrary
# file discovery or full INI copies. Keep the output schema an allowlist.
$taskRoot=[IO.Path]::GetFullPath($ModDirectory).TrimEnd([char[]]'\/')
$taskIssues=[Collections.Generic.List[string]]::new()
function Read-SafeBytes([string]$Relative,[int]$Maximum=131072){
    $taskParts=$Relative.Split([char[]]'\/')
    if($taskParts.Count -eq 0){return $null}
    $taskAt=$taskRoot
    foreach($taskPart in $taskParts){
        if($taskPart -notmatch '^[A-Za-z0-9_.-]+$' -or $taskPart -in @('.','..')){return $null}
        $taskAt=Join-Path $taskAt $taskPart
        if(-not(Test-Path -LiteralPath $taskAt)){return $null}
        $taskInfo=Get-Item -LiteralPath $taskAt -Force
        if($taskInfo.Attributes -band [IO.FileAttributes]::ReparsePoint){return $null}
    }
    if($taskInfo.PSIsContainer -or $taskInfo.Length -gt $Maximum){return $null}
    try{return ,[IO.File]::ReadAllBytes($taskAt)}catch{return $null}
}
function Read-SafeText([string]$Relative,[int]$Maximum=131072){
    $taskBytes=Read-SafeBytes $Relative $Maximum
    if($null -eq $taskBytes){return $null}
    if($taskBytes.Length -ge 2 -and $taskBytes[0] -eq 255 -and $taskBytes[1] -eq 254){return [Text.Encoding]::Unicode.GetString($taskBytes,2,$taskBytes.Length-2)}
    return [Text.Encoding]::UTF8.GetString($taskBytes).TrimStart([char]0xFEFF)
}
function Read-SafeJson([string]$Relative){
    $taskText=Read-SafeText $Relative
    if($null -eq $taskText){return $null}
    # Windows PowerShell unwraps a single-element JSON array on the pipeline.
    # Require an object at the document root before accepting parsed members.
    if(-not $taskText.TrimStart().StartsWith('{')){return $null}
    try{
        $taskJson=$taskText | ConvertFrom-Json
        if($taskJson -is [PSCustomObject]){return $taskJson}
        return $null
    }catch{return $null}
}
function Read-Status([string]$Name){
    $taskValue=Read-SafeJson ('logs/'+$Name)
    if($null -eq $taskValue){$taskValue=Read-SafeJson $Name}
    return $taskValue
}
function Select-Numbers($Value,[string[]]$Keys){
    $taskSelected=[ordered]@{}
    foreach($taskKey in $Keys){
        if($null -eq $Value){continue}
        $taskV=$Value.$taskKey
        if($taskV -is [bool]){$taskSelected[$taskKey]=$taskV}
        elseif($taskV -is [ValueType] -and $taskV -isnot [char] -and $taskV -isnot [DateTime]){
            try{$taskN=[double]$taskV;if(-not [double]::IsNaN($taskN) -and -not [double]::IsInfinity($taskN)){$taskSelected[$taskKey]=$taskV}}catch{}
        }
    }
    return $taskSelected
}
function Add-Enum($Result,$Value,[string]$Key,[string[]]$Allowed){
    if($null -ne $Value -and $Value.$Key -is [string] -and $Allowed -ccontains $Value.$Key){$Result[$Key]=$Value.$Key}
}
function Read-Settings{
    $taskSelection=[ordered]@{}
    $taskPolicies=@{
        'camera.ini'=@('Tracking.Backend','Rendering.CaptureFastPath','Camera.UnitsPerMeter','Camera.Translation');
        'vr.ini'=@('VR.Backend','VR.AutoStart','VR.FirstPerson','VR.StabilizeCamera','VR.ImmersiveReload','VR.ImmersiveScope');
        'hands.ini'=@('Hands.Enabled','Hands.HandWorldCollision','Hands.HeadRelative','Hands.NativeArmReach','Hands.TrackedArmLengthPercent','Hands.MaxArmStretchPercent','Hands.ControllerAim','Hands.DiagnosticMotion','Input.Enabled','Input.NativeActionMenu','Interaction.DebugMeleeInventory','Interaction.BodyGrab','Interaction.NpcLootDrop','Interaction.PhysicalPunches','Interaction.PhysicalMelee','Interaction.PhysicalGunButt','Scope.Enabled');
        'mod.ini'=@('Features.ButtonReload','Features.ImmersiveReload','Features.BodyPouches','Features.TrackedArmVisibility','Features.NativeSupportGrip','Features.FullBody','Features.StrictGameplayFrames','Features.ButtonCrouch','Features.PhysicalCrouch','UI.PickupOutline','Diagnostics.VerboseTraces');
        'reload.ini'=@('Reload.Enabled','Reload.NativeMagazines','Reload.NativeAutomaticMagazines','Reload.NativeShotCasings')
    }
    foreach($taskFile in ($taskPolicies.Keys | Sort-Object)){
        $taskText=Read-SafeText $taskFile
        if($null -eq $taskText){continue}
        $taskSection='';$taskFields=[ordered]@{}
        foreach($taskLine in ($taskText -split '\r?\n')){
            if($taskLine -match '^\s*\[([A-Za-z0-9_]+)\]\s*$'){$taskSection=$Matches[1];continue}
            if($taskLine -notmatch '^\s*([A-Za-z0-9_]+)\s*=\s*([^;#]*?)\s*(?:[;#].*)?$'){continue}
            $taskKey=$taskSection+'.'+$Matches[1];$taskV=$Matches[2]
            if($taskPolicies[$taskFile] -notcontains $taskKey){continue}
            if($taskKey -like '*.Backend'){
                if($taskV -cin @('Auto','Meta','OpenXR','SteamVR')){$taskFields[$taskKey]=$taskV}
            }elseif($taskV -match '^-?[0-9]{1,8}(?:\.[0-9]{1,6})?$'){
                $taskFields[$taskKey]=[double]::Parse($taskV,[Globalization.CultureInfo]::InvariantCulture)
            }
        }
        $taskSelection[$taskFile]=$taskFields
    }
    return $taskSelection
}
function Get-PackageSummary{
    $taskManifest=Read-SafeJson 'payload-manifest.json'
    if($null -eq $taskManifest){$taskManifest=Read-SafeJson 'build-manifest.json'}
    $taskResult=[ordered]@{version='unknown';manifestPresent=($null -ne $taskManifest);files=@()}
    if($null -eq $taskManifest){return $taskResult}
    if($taskManifest.version -is [string] -and $taskManifest.version -match '^(?:vr-dev-)?([0-9]{1,5}\.[0-9]{1,5}\.[0-9]{1,5}\.[0-9]{1,5})(?:-candidate)?$'){$taskResult.version=$Matches[1]}
    if($taskManifest.sourceCommit -is [string] -and $taskManifest.sourceCommit -match '^[0-9a-fA-F]{40}$'){$taskResult.sourceCommit=$taskManifest.sourceCommit.ToLowerInvariant()}
    $taskAllowed=@('BloodMoneyVR.exe','LaunchVR.exe','LaunchCamera.exe','BloodMoneyCamera.dll','BloodMoneyHands.dll','BloodMoneyReload.dll','MetaVRHost.exe','OpenXRVRHost.exe','HandsRelay.exe','BloodMoneyHandsRelay64.dll','MetaTouchTracking.exe','TouchInput.exe','openvr_api.dll','openxr_loader.dll','Collect-Diagnostics.cmd','Collect-Diagnostics.ps1')
    $taskRecords=@()
    foreach($taskName in $taskAllowed){
        $taskEntry=@($taskManifest.files | Where-Object {$_.file -ceq $taskName})
        if($taskEntry.Count -eq 0){continue}
        $taskState='invalid_manifest'
        if($taskEntry.Count -eq 1 -and $taskEntry[0].sha256 -is [string] -and $taskEntry[0].sha256 -match '^[0-9a-fA-F]{64}$'){
            # Read only exact allowlisted package files; reject junctions first.
            $taskBytes=Read-SafeBytes $taskName 67108864
            if($null -eq $taskBytes){$taskState='missing_or_unreadable'}else{
                $taskSha=[Security.Cryptography.SHA256]::Create()
                try{$taskHash=([BitConverter]::ToString($taskSha.ComputeHash($taskBytes))).Replace('-','').ToLowerInvariant()}finally{$taskSha.Dispose()}
                $taskState=if($taskHash -eq $taskEntry[0].sha256.ToLowerInvariant()){'match'}else{'mismatch'}
            }
        }
        $taskRecords+=,[ordered]@{file=$taskName;state=$taskState}
    }
    $taskResult.files=$taskRecords
    return $taskResult
}
function Get-EventCategories{
    $taskResult=@()
    $taskPatterns=[ordered]@{
        access_denied='(?i)access (?:is )?denied|permission denied';
        missing_file='(?i)not found|missing (?:file|export|component|binary)|cannot (?:find|open)';
        unsupported_profile='(?i)unsupported|unknown executable|profile mismatch';
        waiting_tracking='(?i)waiting.*(?:tracking|headset|hands|compositor)|not.visible|not.connected|no.*Touch';
        rejected_frame='(?i)invalid.*frame|rejected.*frame|stale|source frames stopped';
        failed_operation='(?i)\bfailed\b|\bfailure\b|\berror\b|\btimeout\b|timed out';
        stopped_component='(?i)\bstopped\b|\bdisconnected\b|\bexited\b'
    }
    foreach($taskName in @('camera.log','hands.log','reload.log','BloodMoneyVR.log','BloodMoneyOpenXR.log','launch-vr.log','launch-reload.log')){
        # Bounded reads; export counts only, never a source line or path.
        $taskText=Read-SafeText ('logs/'+$taskName) 2097152
        if($null -eq $taskText){$taskText=Read-SafeText $taskName 2097152}
        if($null -eq $taskText){continue}
        $taskLines=@($taskText -split '\r?\n' | Select-Object -Last 200)
        $taskCounts=[ordered]@{}
        foreach($taskKind in $taskPatterns.Keys){$taskCount=@($taskLines | Where-Object {$_ -match $taskPatterns[$taskKind]}).Count;if($taskCount){$taskCounts[$taskKind]=$taskCount}}
        $taskResult+=,[ordered]@{component=$taskName;categories=$taskCounts}
    }
    return $taskResult
}
function Get-ComponentHealth($Camera,$Hands,$HostStatus,$Reload){
    $taskPresent=[ordered]@{camera=($null -ne $Camera);hands=($null -ne $Hands);host=($null -ne $HostStatus);reload=($null -ne $Reload)}
    $taskPids=[Collections.Generic.List[double]]::new();$taskAvailable=0
    foreach($taskComponent in @(
        @{status=$Camera;key='pid'},@{status=$Hands;key='pid'},
        @{status=$HostStatus;key='gamePid'},@{status=$Reload;key='pid'})){
        if($null -eq $taskComponent.status){continue}
        ++$taskAvailable;$taskPid=$taskComponent.status.($taskComponent.key)
        if($taskPid -isnot [ValueType] -or $taskPid -is [bool] -or $taskPid -is [char] -or $taskPid -is [DateTime]){continue}
        try{
            $taskNumber=[double]$taskPid
            if(-not [double]::IsNaN($taskNumber) -and -not [double]::IsInfinity($taskNumber) -and
               $taskNumber -ge 1 -and $taskNumber -le 4294967295 -and [Math]::Floor($taskNumber) -eq $taskNumber){$taskPids.Add($taskNumber)}
        }catch{}
    }
    $taskKnown=$taskPids.Count -ge 2 -and $taskPids.Count -eq $taskAvailable
    $taskAgree=$taskKnown
    if($taskKnown){foreach($taskPid in $taskPids){if($taskPid -ne $taskPids[0]){$taskAgree=$false;break}}}
    # Record only booleans. PIDs and absolute component paths never leave here.
    return [ordered]@{componentPresent=$taskPresent;pidAgreementKnown=$taskKnown;pidAgreement=$taskAgree}
}

$taskCamera=Read-Status 'camera-status.json';$taskHands=Read-Status 'hands-status.json'
$taskHost=Read-Status 'BloodMoneyVR-status.json';$taskReload=Read-Status 'reload-status.json'
$taskOpenXRHost=Read-Status 'BloodMoneyOpenXR-status.json'
$taskCameraSafe=Select-Numbers $taskCamera @('hookInstalled','enabled','gameFocused','uiActive','sceneFrames','captureFrames','captureFailures','captureResult','captureWidth','captureHeight','captureSourceWidth','captureSourceHeight','captureSourceMultisample','captureHz','captureCpuMeanMs','readbackCpuMeanMs','normalizePublishCpuMeanMs','vrRequested','vrHostRunning','vrHostReady','vrHostError','vrVisible','stabilizedAnchorFailures','postFilterTemporalInstalled','postFilterTemporalSuppressed','postFilterTemporalFailures','pickupOutlineSnapshotReads','pickupOutlineSnapshotReuses')
Add-Enum $taskCameraSafe $taskCamera 'screenMode' @('gameplay','menu','inventory','loading','video','movie','scripted','unknown')
Add-Enum $taskCameraSafe $taskCamera 'trackingBackend' @('Auto','Meta','SteamVR','OpenXR')
Add-Enum $taskCameraSafe $taskCamera 'tracking' @('valid','lost','not_connected','not_supported','disabled')
$taskNewRuntime=Select-Numbers $taskCamera @('allowBackendFallback','backendFallbackUsed','vrStartupReady','vrSubmittedFrames','audioDevices','audioActiveDevices','audioSessions','audioVerifiedSessions','audioPolicyAvailable','audioApplied','audioVerified','audioError')
foreach($taskField in $taskNewRuntime.Keys){$taskCameraSafe[$taskField]=$taskNewRuntime[$taskField]}
Add-Enum $taskCameraSafe $taskCamera 'requestedBackend' @('Auto','Meta','OpenXR')
Add-Enum $taskCameraSafe $taskCamera 'backendFallbackReason' @('none','meta_runtime_not_installed','meta_runtime_unavailable','meta_initialization_failed','meta_headset_not_found','meta_host_failed')
Add-Enum $taskCameraSafe $taskCamera 'vrStartupPhase' @('initializing','ready','stopping_meta','backend_stop_timeout','runtime_failed','output_disabled','waiting_for_tracking_or_frames','waiting_for_headset_focus','starting_runtime','waiting_for_meta_tracking','starting_openxr','offline')
Add-Enum $taskCameraSafe $taskCamera 'audioState' @('idle','ready','waiting_vr','default','unavailable','policy_unavailable','ambiguous','disabled_or_disconnected','endpoint_missing','headset_missing','route_failed','restore_failed','recovery_pending','user_override','routed','restart_required','pending_audio')
$taskHandsSafe=Select-Numbers $taskHands @('hookInstalled','enabled','calibrated','trackingError','interactionInstalled','interactionEnabled','interactionSupported','interactionGameplay','interactionPaused','interactionTrackingFresh','inputReady','inputEvents','inputFailures','inputNativeError','handWorldCollision','handCollisionMode','nativeLaserInstalled','bodyGrabInstalled','bodyGrabEnabled','meleeDebugInventoryEnabled')
$taskHandsSafe.runtimeCosts=[ordered]@{}
foreach($taskSection in @('gameplay','nativeAdapter','produce','loot','bodyTick','bodyPreview','actions','targets','handContact','tickInterval')){
    $taskHandsSafe.runtimeCosts[$taskSection]=Select-Numbers $taskHands.runtimeCosts.$taskSection @('samples','lastMs','recentMs','peakMs','over2ms')
}
$taskHostSafe=Select-Numbers $taskHost @('hostReady','hmdPresent','hmdMounted','visible','framesSubmitted','submitResult','error','sourceWidth','sourceHeight','runtimeRefreshHz','hostSubmitHz','observedLeftHz','observedRightHz','stereoPairAvailable','stereoPairCoherent','stereoCaptureGapMs','leftFrameAgeMs','rightFrameAgeMs','ipcReadCpuMeanMs','uploadCpuMeanMs','submitCpuMeanMs')
Add-Enum $taskHostSafe $taskHost 'renderMode' @('scene','scene_hold','ui','scope','context','stale','waiting','stopped')
if($null -ne $taskHost){$taskHostSafe.backend='Meta'}
# Keep both fixed status filenames separate. A leftover Meta status must never
# replace OpenXR data, and raw runtime names, paths and messages are not copied.
$taskOpenXRHostSafe=Select-Numbers $taskOpenXRHost @('sessionState','hostReady','visible','error','framesSubmitted','headTracked','leftTracked','rightTracked','leftInput','rightInput','sourceWidth','sourceHeight','localFloorOffsetMeters')
Add-Enum $taskOpenXRHostSafe $taskOpenXRHost 'renderMode' @('scene','scope','context','ui','waiting')
Add-Enum $taskOpenXRHostSafe $taskOpenXRHost 'phase' @('source_unavailable','initialization_failed','probe_passed','waiting_for_session_ready','running','stopped_error','stopped')
if($null -ne $taskOpenXRHost){$taskOpenXRHostSafe.backend='OpenXR'}
$taskReloadSafe=Select-Numbers $taskReload @('enabled','debugMode','hookInstalled','managed','supported','gameplay','busy','paused','trackingFresh','fireAllowed','committed','commitRejected','blockedReload')
$taskHealth=Get-ComponentHealth $taskCamera $taskHands $taskHost $taskReload
$taskOpenXRHealth=Get-ComponentHealth $taskCamera $taskHands $taskOpenXRHost $taskReload
$taskHealth.componentPresent.openxrHost=($null -ne $taskOpenXRHost)
# Existing agreement fields refer to Meta; OpenXR has its own comparison and
# must have a parsed host status before its agreement can be known.
$taskHealth.pidAgreementBackend='Meta'
$taskHealth.openxrPidAgreementKnown=($null -ne $taskOpenXRHost) -and $taskOpenXRHealth.pidAgreementKnown
$taskHealth.openxrPidAgreement=$taskHealth.openxrPidAgreementKnown -and $taskOpenXRHealth.pidAgreement
$taskReport=[ordered]@{
    formatVersion=1;generatedUtc=[DateTime]::UtcNow.ToString('o');
    privacy=[ordered]@{localExportOnly=$true;automaticUpload=$false;rawLogsIncluded=$false;fullIniIncluded=$false;memoryDumpsIncluded=$false;screenshotsIncluded=$false;pathsIncluded=$false};
    system=[ordered]@{windowsVersion=[Environment]::OSVersion.Version.ToString();process64Bit=[Environment]::Is64BitProcess;os64Bit=[Environment]::Is64BitOperatingSystem};
    package=(Get-PackageSummary);settings=(Read-Settings);
    health=$taskHealth;
    components=[ordered]@{camera=$taskCameraSafe;hands=$taskHandsSafe;host=$taskHostSafe;openxrHost=$taskOpenXRHostSafe;reload=$taskReloadSafe};
    logEventCategories=@(Get-EventCategories)
}
if(-not $OutputDirectory){$OutputDirectory=Join-Path $taskRoot 'diagnostics'}
$taskOutput=[IO.Path]::GetFullPath($OutputDirectory)
[IO.Directory]::CreateDirectory($taskOutput) | Out-Null
$taskId=[DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss')+'-'+[Guid]::NewGuid().ToString('N').Substring(0,8)
$taskStage=Join-Path $taskOutput ('report-'+$taskId)
[IO.Directory]::CreateDirectory($taskStage) | Out-Null
$taskZip=Join-Path $taskOutput ('BloodMoneyVR-report-'+$taskId+'.zip')
try{
    [IO.File]::WriteAllText((Join-Path $taskStage 'report.json'),($taskReport | ConvertTo-Json -Depth 12),[Text.UTF8Encoding]::new($false))
    [IO.File]::WriteAllText((Join-Path $taskStage 'README.txt'),"Blood Money VR local diagnostic report.`r`nContains allowlisted technical status/settings, package hash results and error category counts.`r`ncomponents.host contains Meta status; components.openxrHost contains OpenXR status. Neither is selected as the active runtime by guesswork.`r`nhealth.componentPresent means a status file parsed, not that its process is running. PID agreement is exported as booleans only; ordinary agreement fields refer to Meta, openxrPidAgreement fields to OpenXR.`r`nNo raw logs, personal paths, screenshots, saves, full configuration or memory dumps are included.`r`nNo report was sent anywhere. Review these files before sharing this ZIP manually.`r`n",[Text.UTF8Encoding]::new($false))
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [IO.Compression.ZipFile]::CreateFromDirectory($taskStage,$taskZip)
}finally{
    # Remove only the two generated files; no recursive removal of a computed path.
    foreach($taskName in @('report.json','README.txt')){[IO.File]::Delete((Join-Path $taskStage $taskName))}
    [IO.Directory]::Delete($taskStage,$false)
}
Write-Output ('Local report created: '+$taskZip)
Write-Output 'Nothing was uploaded. Review the archive before sharing it manually.'
