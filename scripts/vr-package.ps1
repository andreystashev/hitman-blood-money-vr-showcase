# Shared package protection/assets; no compilation or tests here.
function Get-VRSourceCommit([string]$Root) {
    if((Test-Path -LiteralPath (Join-Path $Root '.git')) -and (Get-Command git -ErrorAction SilentlyContinue)){
        $taskRevision=(& git -C $Root rev-parse HEAD)
        if($LASTEXITCODE -eq 0 -and $taskRevision -match '^[0-9a-f]{40}$'){return $taskRevision}
    }
    $taskRevisionFile=Join-Path $Root 'source-revision.txt'
    if(Test-Path -LiteralPath $taskRevisionFile -PathType Leaf){
        $taskRevision=(Get-Content -LiteralPath $taskRevisionFile -Raw).Trim()
        if($taskRevision -match '^[0-9a-f]{40}$'){return $taskRevision}
    }
    return $null
}

function Assert-VRPackageIdle([string]$Directory) {
    $taskAbsolute=[IO.Path]::GetFullPath($Directory).TrimEnd([IO.Path]::DirectorySeparatorChar)+[IO.Path]::DirectorySeparatorChar
    foreach($taskProcess in @(Get-Process -Name HitmanBloodMoney,MetaVRHost,OpenXRVRHost,HandsRelay,TouchInput,MetaTouchTracking -ErrorAction SilentlyContinue)){
        $taskPaths=@($taskProcess.Path)
        if($taskProcess.ProcessName -eq 'HitmanBloodMoney'){
            $taskPaths+=@($taskProcess.Modules | ForEach-Object {$_.FileName})
        }
        foreach($taskPath in $taskPaths){
            if($taskPath -and $taskPath.StartsWith($taskAbsolute,[StringComparison]::OrdinalIgnoreCase)){
                throw "Package is in use by $($taskProcess.ProcessName) PID $($taskProcess.Id). Choose another OutputDirectory or close that session first."
            }
        }
    }
}

function Copy-VRComponentAssets([string]$Root,[string]$Directory,[string[]]$Components) {
    New-Item -ItemType Directory -Force $Directory | Out-Null
    $taskFiles=@()
    if('Camera' -in $Components){
        $taskRendererSource=Join-Path $Root 'vendor/dxvk-x86'
        $taskRendererTarget=Join-Path $Directory 'renderer-dxvk-x86'
        New-Item -ItemType Directory -Force $taskRendererTarget | Out-Null
        foreach($taskRendererFile in @('d3d9.dll','LICENSE','provenance.json')){
            Copy-Item -LiteralPath (Join-Path $taskRendererSource $taskRendererFile) -Destination (Join-Path $taskRendererTarget $taskRendererFile) -Force
        }
        $taskFiles+=@('vr.ini','camera.ini','Check-Camera.ps1',
            'vendor/openvr_api.dll','vendor/OPENVR-LICENSE',
            'vendor/openxr_loader.dll','vendor/OPENXR-LICENSE','vendor/JSONCPP-LICENSE')
    }
    if('Hands' -in $Components){$taskFiles+=@('weapon-grips.ini','grip-tuning.ini','Edit-Grip-Tuning.cmd','hands/hands.ini')}
    if('Reload' -in $Components){$taskFiles+='reload/reload.ini'}
    $taskFiles+=@('vendor/MINHOOK-LICENSE','vendor/oculus/LICENSE.txt','THIRD-PARTY-AUDIO.txt')
    foreach($taskFile in $taskFiles | Select-Object -Unique){
        $taskDestination=Join-Path $Directory ([IO.Path]::GetFileName($taskFile))
        if($taskFile.EndsWith('.ini') -and (Test-Path -LiteralPath $taskDestination)){continue}
        Copy-Item -LiteralPath (Join-Path $Root $taskFile) -Destination $taskDestination -Force
    }
}

# One profile identity for seeding packages and describing release provenance.
function Get-VRPackageProfile([string]$Directory) {
    $taskProfileOutput=[IO.Path]::GetFullPath($Directory).TrimEnd([char[]]'\/')
    $taskProfileName=Split-Path -Leaf $taskProfileOutput
    if($taskProfileName -eq 'dist-vr-main'){
        return 'profiles/dev-0.1.8.181'
    }elseif($taskProfileName -match '^dist-vr-dev-(\d+\.\d+\.\d+\.\d+)$'){
        return 'profiles/dev-'+$Matches[1]
    }
    return $null
}

# Main reuses the promoted profile; versioned dev packages use their own defaults.
# Validate the whole profile first; rebuilding preserves existing user INIs.
function Initialize-VRDevProfile([string]$Root,[string]$Directory) {
    $taskProfileOutput=[IO.Path]::GetFullPath($Directory).TrimEnd([char[]]'\/')
    $taskProfileRelative=Get-VRPackageProfile $taskProfileOutput
    if(-not $taskProfileRelative){return}
    $taskProfileDirectory=Join-Path $Root $taskProfileRelative
    $taskProfileFiles=@('camera.ini','vr.ini','hands.ini','reload.ini','mod.ini',
        'weapon-grips.ini','grip-tuning.ini')
    foreach($taskProfileFile in $taskProfileFiles){
        $taskProfileSource=Join-Path $taskProfileDirectory $taskProfileFile
        if(-not(Test-Path -LiteralPath $taskProfileSource -PathType Leaf) -or
            (Get-Item -LiteralPath $taskProfileSource).Length -eq 0){
            throw "Dev package requires a complete profile before building: $taskProfileSource. Copy the previous version's seven INIs into $taskProfileDirectory and review the defaults."
        }
        $taskProfileTarget=Join-Path $taskProfileOutput $taskProfileFile
        if((Test-Path -LiteralPath $taskProfileTarget) -and
            -not(Test-Path -LiteralPath $taskProfileTarget -PathType Leaf)){
            throw "Dev package INI target is not a file: $taskProfileTarget"
        }
    }
    New-Item -ItemType Directory -Force $taskProfileOutput | Out-Null
    foreach($taskProfileFile in $taskProfileFiles){
        $taskProfileTarget=Join-Path $taskProfileOutput $taskProfileFile
        if(-not(Test-Path -LiteralPath $taskProfileTarget)){
            Copy-Item -LiteralPath (Join-Path $taskProfileDirectory $taskProfileFile) -Destination $taskProfileTarget
        }
    }
}
