param([string]$OutputDirectory='dist-hands-0.4',[switch]$GameplayOnly,[int]$Jobs=4)
$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot 'scripts/vr-package.ps1')
$taskTargets=@('hands.dll')
$taskTests=@('hands.*','camera.crouch.*','weapons.grip.*','weapons.scope-*','weapons.aim.*','controls.input.*','interaction.references.*')
if(-not $GameplayOnly){
    $taskTargets+=@('hands.launcher','touch.tracking','touch.input','hands.relay','relay.launcher')
    $taskTests+=@('tracking.*','controls.helper.*','launchers.relay-self')
}
& (Join-Path $PSScriptRoot 'dev-vr.ps1') -Action Check -BuildTarget $taskTargets -Test $taskTests -OutputDirectory $OutputDirectory -Jobs $Jobs
Copy-VRComponentAssets $PSScriptRoot (Join-Path $PSScriptRoot $OutputDirectory) @('Hands')
