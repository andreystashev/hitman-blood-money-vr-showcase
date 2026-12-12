param([string]$OutputDirectory='dist-0.7.2',[switch]$CameraOnly,[int]$Jobs=4)
$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot 'scripts/vr-package.ps1')
$taskTargets=@('camera.dll','vr.host')
$taskTests=@('camera.*','render.*','settings.*','ipc.bridge.*','ipc.vr-math.*')
if(-not $CameraOnly){
    $taskTargets+=@('camera.launcher','camera.probe')
    $taskTests+=@('launchers.camera-*')
}
& (Join-Path $PSScriptRoot 'dev-vr.ps1') -Action Check -BuildTarget $taskTargets -Test $taskTests -OutputDirectory $OutputDirectory -Jobs $Jobs
Copy-VRComponentAssets $PSScriptRoot (Join-Path $PSScriptRoot $OutputDirectory) @('Camera')
