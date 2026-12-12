param([string]$OutputDirectory='dist-vr-0.10',[string]$GameExe=$env:VR_GAME_EXE,[switch]$ChecksOnly,[int]$Jobs=4)
$ErrorActionPreference='Stop'
if($ChecksOnly){
    & (Join-Path $PSScriptRoot 'test-vr.ps1') -Module Interaction -GameExe $GameExe -OutputDirectory $OutputDirectory -Jobs $Jobs
}else{
    & (Join-Path $PSScriptRoot 'build-vr.ps1') -OutputDirectory $OutputDirectory -Jobs $Jobs -GameExe $GameExe
}
