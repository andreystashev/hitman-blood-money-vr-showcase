param([string]$OutputDirectory='dist-reload-0.2',[string]$BaseDirectory='dist-vr-render-preview',[string]$CameraDirectory='',
    [switch]$ComponentsOnly,[string]$GameExe=$env:VR_GAME_EXE,[switch]$ButtonOnly,[int]$Jobs=4)
$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot 'scripts/vr-package.ps1')
$taskDist=Join-Path $PSScriptRoot $OutputDirectory
Assert-VRPackageIdle $taskDist
$taskTargets=@('reload.dll','reload.launcher')
if($ComponentsOnly){
    if(-not(Test-Path -LiteralPath (Join-Path $taskDist 'BloodMoneyCamera.dll'))){throw 'Build the current camera before reload components.'}
}else{
    $taskBase=Join-Path $PSScriptRoot $BaseDirectory
    foreach($taskName in @('LaunchCamera.exe','MetaVRHost.exe','openvr_api.dll','camera.ini','BloodMoneyHands.dll',
        'HandsRelay.exe','BloodMoneyHandsRelay64.dll','MetaTouchTracking.exe','TouchInput.exe','hands.ini',
        'OPENVR-LICENSE','MINHOOK-LICENSE','LICENSE.txt')){
        $taskSource=Join-Path $taskBase $taskName
        if(-not(Test-Path -LiteralPath $taskSource)){throw "Base VR package is incomplete: $taskSource"}
    }
    New-Item -ItemType Directory -Force $taskDist | Out-Null
    foreach($taskSource in Get-ChildItem -LiteralPath $taskBase -File){
        if($taskSource.Extension -notin @('.exe','.dll','.ini','.txt')){continue}
        $taskDestination=Join-Path $taskDist $taskSource.Name
        if($taskSource.Extension -eq '.ini' -and (Test-Path -LiteralPath $taskDestination)){continue}
        Copy-Item -LiteralPath $taskSource.FullName -Destination $taskDestination -Force
    }
    if($CameraDirectory){
        Copy-Item -LiteralPath (Join-Path (Join-Path $PSScriptRoot $CameraDirectory) 'BloodMoneyCamera.dll') -Destination $taskDist -Force
    }else{$taskTargets+='camera.dll'}
}
$taskTests=@('reload.*','launchers.reload-*','integration.camera-export.*')
if($ButtonOnly){$taskTests=@('reload.game.*','reload.native-exe','launchers.reload-self','integration.camera-export.*')}
if($ComponentsOnly){$taskTests+='integration.ownership.*'}
& (Join-Path $PSScriptRoot 'dev-vr.ps1') -Action Check -BuildTarget $taskTargets -Test $taskTests -OutputDirectory $OutputDirectory -GameExe $GameExe -Jobs $Jobs
Copy-VRComponentAssets $PSScriptRoot $taskDist @('Reload')
