param([switch]$PackageOnly, [string]$PackageDirectory='dist-vr-main')
$ErrorActionPreference='Stop'
$taskVrCheckRoot=$PSScriptRoot
if(-not(Test-Path -LiteralPath (Join-Path $taskVrCheckRoot 'build-manifest.json'))){
    $taskVrCheckRoot=Join-Path $taskVrCheckRoot $PackageDirectory
}
$taskVrCheckManifest=Get-Content -LiteralPath (Join-Path $taskVrCheckRoot 'build-manifest.json') -Raw | ConvertFrom-Json
$taskVrCheckNames=@($taskVrCheckManifest.files | ForEach-Object {$_.file})
if('Launch-BloodMoney-VR.cmd' -in $taskVrCheckNames -and 'BloodMoneyVR.exe' -notin $taskVrCheckNames){
    throw 'Incomplete checked VR package: BloodMoneyVR.exe is required for Launch-BloodMoney-VR.cmd.'
}
foreach($taskVrCheckFile in $taskVrCheckManifest.files){
    $taskVrCheckPath=Join-Path $taskVrCheckRoot $taskVrCheckFile.file
    $taskVrCheckHash=(Get-FileHash -LiteralPath $taskVrCheckPath -Algorithm SHA256).Hash
    if($taskVrCheckHash -ne $taskVrCheckFile.sha256){
        if([IO.Path]::GetExtension($taskVrCheckFile.file) -eq '.ini'){Write-Warning "Configuration edited: $($taskVrCheckFile.file)";continue}
        throw "Package changed since build: $($taskVrCheckFile.file)"
    }
}
$taskOpenXRFiles=@('OpenXRVRHost.exe','openxr_loader.dll','OPENXR-LICENSE','JSONCPP-LICENSE')
if(@($taskOpenXRFiles | Where-Object {$_ -in $taskVrCheckNames -or (Test-Path -LiteralPath (Join-Path $taskVrCheckRoot $_))}).Count){
    foreach($taskOpenXRFile in $taskOpenXRFiles){
        if($taskOpenXRFile -notin $taskVrCheckNames -or
           -not(Test-Path -LiteralPath (Join-Path $taskVrCheckRoot $taskOpenXRFile) -PathType Leaf)){
            throw "Incomplete checked OpenXR backend: $taskOpenXRFile. Host, loader and notices must come from one checked package."
        }
    }
    Write-Output 'OpenXR host, loader and third-party notices: complete checked group PASS.'
}
# Hashes cannot catch a correctly hashed INI that Windows cannot read.
$taskReloadIni=Join-Path $taskVrCheckRoot 'reload.ini'
if(Test-Path -LiteralPath $taskReloadIni){
    if(-not ('BloodMoneyVrIniCheck' -as [type])){
        Add-Type -TypeDefinition @"
using System.Runtime.InteropServices;
public static class BloodMoneyVrIniCheck {
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode)]
    public static extern int GetPrivateProfileInt(string section, string key, int fallback, string file);
}
"@
    }
    $taskReloadIni=[IO.Path]::GetFullPath($taskReloadIni)
    $taskReloadText=[IO.File]::ReadAllText($taskReloadIni)
    foreach($taskReloadKey in @('NativeMagazines','NativeAutomaticMagazines','NativeWeaponParts')){
        $taskReloadSetting=[regex]::Match($taskReloadText,'(?m)^\s*'+$taskReloadKey+'\s*=\s*(\d+)\s*$')
        if(-not $taskReloadSetting.Success){continue}
        $taskReloadActual=[BloodMoneyVrIniCheck]::GetPrivateProfileInt('Reload',$taskReloadKey,-12345,$taskReloadIni)
        if($taskReloadActual -ne [int]$taskReloadSetting.Groups[1].Value){
            throw "Windows cannot read reload.ini [Reload] $taskReloadKey as written. Save as UTF-8 WITHOUT BOM or UTF-16LE."
        }
    }
    Write-Output 'Reload INI: Windows API settings PASS.'
}
Write-Output "Package $($taskVrCheckManifest.version): $($taskVrCheckManifest.files.Count) file hashes PASS."
if(-not $PackageOnly){Write-Output "Features: $($taskVrCheckManifest.features -join ', ')"}
if($PackageOnly){return}
$taskVrCheckGames=@(Get-Process HitmanBloodMoney -ErrorAction SilentlyContinue)
foreach($taskVrCheckGame in $taskVrCheckGames){
    Write-Output "Game PID $($taskVrCheckGame.Id):"
    & (Join-Path $taskVrCheckRoot 'LaunchVR.exe') --inspect $taskVrCheckGame.Id
    if($LASTEXITCODE){throw 'Cannot enumerate x86 game modules.'}
}
foreach($taskVrCheckStatus in @('camera-status.json','hands-status.json','reload-status.json','BloodMoneyVR-status.json')){
    $taskVrCheckStatusPath=Join-Path $taskVrCheckRoot ('logs/'+$taskVrCheckStatus)
    if(-not(Test-Path -LiteralPath $taskVrCheckStatusPath -PathType Leaf)){$taskVrCheckStatusPath=Join-Path $taskVrCheckRoot $taskVrCheckStatus}
    if(Test-Path -LiteralPath $taskVrCheckStatusPath){
        $taskVrCheckState=Get-Content -LiteralPath $taskVrCheckStatusPath -Raw | ConvertFrom-Json
        Write-Output "$taskVrCheckStatus (recorded PID $($taskVrCheckState.pid); active=$($taskVrCheckState.pid -in $taskVrCheckGames.Id)):"
        $taskVrCheckState | Format-List
    }else{Write-Output "${taskVrCheckStatus}: no session recorded yet."}
}
