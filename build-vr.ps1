param([string]$OutputDirectory = 'dist-vr-main', [switch]$PackageOnly,
    [ValidateSet('Full','Camera','Weapons','Hands','Interaction')][string]$Module='Full',
    [string]$BaseDirectory='dist-vr-main', [switch]$Plan, [int]$Jobs=4,
    [string]$GameExe=$env:VR_GAME_EXE)

$ErrorActionPreference = 'Stop'
$taskVrRoot = $PSScriptRoot
$taskVrDist = Join-Path $taskVrRoot $OutputDirectory
$taskVrSteps = switch ($Module) {
    'Full' { 'camera + host + launcher checks'; 'hands + tracking/relay checks'; 'interaction checks'; 'reload + ownership integration checks' }
    'Camera' { 'camera DLL + host + camera/render/IPC checks' }
    'Weapons' { 'hands DLL + gameplay/aim/grip checks'; 'interaction checks'; 'reload DLL + button reload/native guard/ownership checks' }
    'Hands' { 'hands + tracking/relay checks'; 'interaction checks' }
    'Interaction' { 'hands DLL + gameplay/aim/grip checks'; 'interaction checks'; 'reload DLL + button reload/native guard/ownership checks' }
}
if($Plan){Write-Output "Module: $Module; output: $taskVrDist"; $taskVrSteps; return}
if($PackageOnly -and $Module -ne 'Full'){throw 'Use Module for a checked component build, or PackageOnly for packaging; not both.'}
. (Join-Path $taskVrRoot 'scripts/vr-package.ps1')
Assert-VRPackageIdle $taskVrDist
# Reproducible dev release settings; existing user INIs always win.
Initialize-VRDevProfile $taskVrRoot $taskVrDist
# A scoped build reuses the checked package's other components and its INIs.
# Copy package files only: no stale runtime status, logs or old manifest.
if($Module -ne 'Full'){
    $taskVrBase=Join-Path $taskVrRoot $BaseDirectory
    if(-not(Test-Path -LiteralPath (Join-Path $taskVrBase 'build-manifest.json'))){throw 'Scoped builds need a complete BaseDirectory. Run a Full build first.'}
    & (Join-Path $taskVrBase 'Check-VR.ps1') -PackageOnly
    if((Test-Path -LiteralPath (Join-Path $taskVrDist 'build-manifest.json')) -and
       [IO.Path]::GetFullPath($taskVrDist) -ne [IO.Path]::GetFullPath($taskVrBase)){
        & (Join-Path $taskVrDist 'Check-VR.ps1') -PackageOnly
    }
    New-Item -ItemType Directory -Force $taskVrDist | Out-Null
    foreach($taskVrSeed in (Get-Content -LiteralPath (Join-Path $taskVrBase 'build-manifest.json') -Raw | ConvertFrom-Json).files){
        $taskVrSeedTarget=Join-Path $taskVrDist $taskVrSeed.file
        if(-not(Test-Path -LiteralPath $taskVrSeedTarget)){
            New-Item -ItemType Directory -Force (Split-Path -Parent $taskVrSeedTarget) | Out-Null
            Copy-Item -LiteralPath (Join-Path $taskVrBase $taskVrSeed.file) -Destination $taskVrSeedTarget
        }
    }
}
$taskRenderTokens = $null
$taskRenderErrors = $null
[System.Management.Automation.Language.Parser]::ParseFile(
    (Join-Path $taskVrRoot 'Measure-VRRendering.ps1'), [ref]$taskRenderTokens, [ref]$taskRenderErrors) | Out-Null
if ($taskRenderErrors.Count) { throw "Rendering sampler syntax errors: $taskRenderErrors" }

# Resolve the graph once: shared objects and fixtures are never built twice.
if(-not $PackageOnly){
    $taskModules=switch($Module){
        'Full' {@('Full')}
        'Camera' {@('Camera','Rendering','Settings')}
        'Weapons' {@('Hands','Weapons','Controls','Interaction','Reload','Integration')}
        'Hands' {@('Hands','Weapons','Controls','Interaction','Tracking')}
        'Interaction' {@('Hands','Weapons','Controls','Interaction','Reload','Integration')}
    }
    $taskTargets=switch($Module){
        'Full' {@('camera.dll','camera.launcher','installed.launcher','camera.probe','vr.host','vr.openxr-host','hands.dll','touch.tracking','touch.input','hands.relay','relay.launcher','reload.dll','reload.launcher')}
        'Camera' {@('camera.dll','vr.host','vr.openxr-host')}
        'Hands' {@('hands.dll','touch.tracking','touch.input','hands.relay','relay.launcher')}
        default {@('hands.dll','reload.dll','reload.launcher')}
    }
    if($Module -ne 'Full' -and -not(Test-Path -LiteralPath (Join-Path $taskVrDist 'BloodMoneyVR.exe') -PathType Leaf)){
        $taskTargets+='installed.launcher'
    }
    & (Join-Path $taskVrRoot 'dev-vr.ps1') -Action Check -Module $taskModules -BuildTarget $taskTargets -OutputDirectory $OutputDirectory -Jobs $Jobs -GameExe $GameExe
    Copy-VRComponentAssets $taskVrRoot $taskVrDist @('Camera','Hands','Reload')
}
# PackageOnly refreshes aliases/docs after already checked component builds.
if (Test-Path -LiteralPath (Join-Path $taskVrDist 'LaunchReload.exe') -PathType Leaf) {
    Move-Item -LiteralPath (Join-Path $taskVrDist 'LaunchReload.exe') -Destination (Join-Path $taskVrDist 'LaunchVR.exe') -Force
}

foreach ($taskVrName in @('LaunchCamera.exe', 'BloodMoneyCamera.dll', 'MetaVRHost.exe',
        'OpenXRVRHost.exe','openxr_loader.dll','OPENXR-LICENSE','JSONCPP-LICENSE',
        'openvr_api.dll', 'BloodMoneyHands.dll', 'HandsRelay.exe',
        'BloodMoneyHandsRelay64.dll', 'MetaTouchTracking.exe', 'TouchInput.exe', 'camera.ini', 'vr.ini', 'hands.ini',
        'BloodMoneyReload.dll', 'LaunchVR.exe', 'BloodMoneyVR.exe', 'reload.ini')) {
    $taskVrFile = Get-Item -LiteralPath (Join-Path $taskVrDist $taskVrName) -ErrorAction Stop
    if ($taskVrFile.PSIsContainer -or $taskVrFile.Length -eq 0) {
        throw "Unified package file is missing or empty: $taskVrName"
    }
}
$taskVrReadme = Join-Path $taskVrRoot 'installer/README-EN.txt'
foreach ($taskVrAsset in @('Launch-BloodMoney-VR.cmd','Check-VR.ps1',
        'Collect-Diagnostics.cmd','Collect-Diagnostics.ps1','Measure-VRRendering.ps1',
        'Record-VR.ps1','Record-BloodMoney-VR.cmd','scripts/record-vr.py')) {
    Copy-Item -LiteralPath (Join-Path $taskVrRoot $taskVrAsset) -Destination $taskVrDist -Force
}
Copy-Item -LiteralPath $taskVrReadme -Destination (Join-Path $taskVrDist 'README-EN.txt') -Force
if(-not(Test-Path -LiteralPath (Join-Path $taskVrDist 'mod.ini'))){
    Copy-Item -LiteralPath (Join-Path $taskVrRoot 'mod.ini') -Destination $taskVrDist
}
$taskVrValidationScope=$Module
if($PackageOnly){
    $taskVrValidationScope='PackageOnly'
    $taskVrOldManifest=Join-Path $taskVrDist 'build-manifest.json'
    if(Test-Path -LiteralPath $taskVrOldManifest){
        $taskVrPreviousValidation=(Get-Content -LiteralPath $taskVrOldManifest -Raw | ConvertFrom-Json).validationScope
        if($taskVrPreviousValidation){$taskVrValidationScope=$taskVrPreviousValidation}
    }
}
& (Join-Path $taskVrRoot 'write-vr-manifest.ps1') -OutputDirectory $OutputDirectory -ValidationScope $taskVrValidationScope
if ($PackageOnly) { Write-Output "Unified VR package refreshed from existing components: $taskVrDist" }
else { Write-Output "Checked VR package ($Module): $taskVrDist" }
