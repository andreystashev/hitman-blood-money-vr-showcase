param([ValidateSet('Optimized','Baseline')][string]$Mode='Optimized')
$ErrorActionPreference='Stop'
$taskComparePackage=$PSScriptRoot
if(-not(Test-Path -LiteralPath (Join-Path $taskComparePackage 'BloodMoneyVR.exe') -PathType Leaf)){
    throw 'Run the copy beside BloodMoneyVR.exe in the performance preview package.'
}
if(@(Get-Process -Name HitmanBloodMoney,OpenXRVRHost,MetaVRHost -ErrorAction SilentlyContinue).Count){
    throw 'Close the game and its VR host before changing the comparison mode.'
}
if(-not ('BloodMoneyVRUploadComparisonIni' -as [type])){
    Add-Type -TypeDefinition @'
using System.Runtime.InteropServices;
public static class BloodMoneyVRUploadComparisonIni {
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static extern bool WritePrivateProfileString(string section, string key, string value, string file);
}
'@
}
$taskCompareValue=if($Mode -eq 'Optimized'){'1'}else{'0'}
$taskCompareSettings=@(
    @{File='vr.ini';Section='VR';Key='OpenXRSkipUnchangedUploads';Value=$taskCompareValue},
    @{File='mod.ini';Section='Diagnostics';Key='PerformanceLogging';Value='1'},
    @{File='camera.ini';Section='Rendering';Key='GPUInteropProbe';Value='1'}
)
foreach($taskCompareSetting in $taskCompareSettings){
    $taskCompareIni=Join-Path $taskComparePackage $taskCompareSetting.File
    if(-not(Test-Path -LiteralPath $taskCompareIni -PathType Leaf)){throw ('Missing package settings: '+$taskCompareSetting.File)}
    if(-not [BloodMoneyVRUploadComparisonIni]::WritePrivateProfileString($taskCompareSetting.Section,$taskCompareSetting.Key,$taskCompareSetting.Value,$taskCompareIni)){
        throw ('Could not save comparison setting: '+$taskCompareSetting.Key)
    }
}
Write-Output ('OpenXR upload comparison: '+$Mode+'. Performance logging and the GPU compatibility probe are enabled.')
Write-Output 'Use the same renderer, VR connection, mission and game settings for both runs.'
