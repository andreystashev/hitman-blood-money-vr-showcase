# Exercise the real CMD dispatch with harmless GUI executable stubs.
# No game, VR runtime, installer or installed mod executable is started.
$ErrorActionPreference='Stop'
$taskDispatchRoot=Split-Path -Parent $PSScriptRoot
$taskDispatchFixture=[IO.Path]::GetFullPath((Join-Path ([IO.Path]::GetTempPath()) ('BloodMoneyVR-dispatch-tests-'+[Guid]::NewGuid().ToString('N'))))
$taskDispatchChecks=0
function Assert-Dispatch([bool]$Condition,[string]$Message){
    if(-not $Condition){throw "Launch dispatch fixture: $Message"}
    $script:taskDispatchChecks++
}
function New-DispatchPackage([string]$Directory){
    New-Item -ItemType Directory -Path $Directory -Force | Out-Null
    Copy-Item -LiteralPath (Join-Path $taskDispatchRoot 'Launch-BloodMoney-VR.cmd') -Destination $Directory
    foreach($taskName in @('BloodMoneyVR.exe','LaunchVR.exe')){
        Copy-Item -LiteralPath $taskDispatchStub -Destination (Join-Path $Directory $taskName)
    }
    [IO.File]::WriteAllText((Join-Path $Directory 'build-manifest.json'),'{}')
}
function Invoke-Dispatch([string]$Script,[string]$Arguments,[string]$ExpectedExe,[string]$ExpectedArgs='',[int]$ExpectedExit=0){
    if(Test-Path -LiteralPath $taskDispatchLog){Remove-Item -LiteralPath $taskDispatchLog}
    $taskInfo=New-Object Diagnostics.ProcessStartInfo
    $taskInfo.FileName=$env:ComSpec
    $taskInfo.Arguments='/d /c ""'+$Script+'" '+$Arguments+'"'
    $taskInfo.UseShellExecute=$false
    $taskInfo.CreateNoWindow=$true
    $taskInfo.RedirectStandardInput=$true
    $taskInfo.RedirectStandardOutput=$true
    $taskInfo.RedirectStandardError=$true
    $taskInfo.EnvironmentVariables['LOCALAPPDATA']=$taskDispatchLocal
    $taskInfo.EnvironmentVariables['BLOODMONEY_LAUNCH_FIXTURE_LOG']=$taskDispatchLog
    $taskProcess=New-Object Diagnostics.Process
    $taskProcess.StartInfo=$taskInfo
    try{
        [void]$taskProcess.Start()
        $taskProcess.StandardInput.Close()
        if(-not $taskProcess.WaitForExit(5000)){$taskProcess.Kill();throw 'CMD fixture timed out'}
        $taskOutput=$taskProcess.StandardOutput.ReadToEnd()+$taskProcess.StandardError.ReadToEnd()
        Assert-Dispatch ($taskProcess.ExitCode -eq $ExpectedExit) ("exit code for $Script $Arguments; output: $taskOutput")
    }finally{$taskProcess.Dispose()}
    # START returns before the harmless GUI stub writes its result.
    $taskWait=[Diagnostics.Stopwatch]::StartNew()
    while($ExpectedExe -and -not(Test-Path -LiteralPath $taskDispatchLog) -and $taskWait.ElapsedMilliseconds -lt 3000){Start-Sleep -Milliseconds 20}
    $taskTrace=if(Test-Path -LiteralPath $taskDispatchLog){[IO.File]::ReadAllText($taskDispatchLog).TrimEnd()}else{''}
    $taskExpected=if($ExpectedExe){$ExpectedExe+'|'+$ExpectedArgs}else{''}
    Assert-Dispatch ($taskTrace -eq $taskExpected) ("dispatch for $Script $Arguments; got: $taskTrace")
}
try{
    New-Item -ItemType Directory -Path $taskDispatchFixture | Out-Null
    $taskDispatchStub=Join-Path $taskDispatchFixture 'harmless-stub.exe'
    $taskDispatchLog=Join-Path $taskDispatchFixture 'dispatch.log'
    $taskDispatchLocal=Join-Path $taskDispatchFixture 'isolated local appdata'
    $taskStubSource=@'
using System;
using System.Diagnostics;
using System.IO;
public static class DispatchStub {
    public static int Main(string[] args) {
        File.AppendAllText(Environment.GetEnvironmentVariable("BLOODMONEY_LAUNCH_FIXTURE_LOG"),
            Process.GetCurrentProcess().MainModule.FileName + "|" + String.Join("|", args) + Environment.NewLine);
        return 0;
    }
}
'@
    Add-Type -TypeDefinition $taskStubSource -OutputAssembly $taskDispatchStub -OutputType WindowsApplication
    $taskPackage=Join-Path $taskDispatchFixture 'standalone package'
    New-DispatchPackage $taskPackage
    $taskCheckout=Join-Path $taskDispatchFixture 'source checkout'
    New-Item -ItemType Directory -Path $taskCheckout | Out-Null
    Copy-Item -LiteralPath (Join-Path $taskDispatchRoot 'Launch-BloodMoney-VR.cmd') -Destination $taskCheckout
    $taskMain=Join-Path $taskCheckout 'dist-vr-main'
    New-DispatchPackage $taskMain
    $taskInstalled=Join-Path $taskDispatchLocal 'BloodMoneyVR'
    New-Item -ItemType Directory -Path $taskInstalled -Force | Out-Null
    Copy-Item -LiteralPath $taskDispatchStub -Destination (Join-Path $taskInstalled 'BloodMoneyVR.exe')
    $taskArgumentText='"game path with spaces.exe" --fixture "value with spaces"'
    $taskExpectedArgs='game path with spaces.exe|--fixture|value with spaces'
    Invoke-Dispatch (Join-Path $taskPackage 'Launch-BloodMoney-VR.cmd') '' (Join-Path $taskPackage 'BloodMoneyVR.exe')
    Invoke-Dispatch (Join-Path $taskPackage 'Launch-BloodMoney-VR.cmd') $taskArgumentText (Join-Path $taskPackage 'LaunchVR.exe') $taskExpectedArgs
    Invoke-Dispatch (Join-Path $taskCheckout 'Launch-BloodMoney-VR.cmd') '' (Join-Path $taskMain 'BloodMoneyVR.exe')
    Invoke-Dispatch (Join-Path $taskCheckout 'Launch-BloodMoney-VR.cmd') $taskArgumentText (Join-Path $taskMain 'LaunchVR.exe') $taskExpectedArgs
    Remove-Item -LiteralPath (Join-Path $taskMain 'build-manifest.json')
    Invoke-Dispatch (Join-Path $taskCheckout 'Launch-BloodMoney-VR.cmd') '' (Join-Path $taskInstalled 'BloodMoneyVR.exe')
    Invoke-Dispatch (Join-Path $taskCheckout 'Launch-BloodMoney-VR.cmd') $taskArgumentText '' '' 2
    Remove-Item -LiteralPath (Join-Path $taskPackage 'BloodMoneyVR.exe')
    Invoke-Dispatch (Join-Path $taskPackage 'Launch-BloodMoney-VR.cmd') '' '' '' 2
    Remove-Item -LiteralPath (Join-Path $taskInstalled 'BloodMoneyVR.exe')
    Invoke-Dispatch (Join-Path $taskCheckout 'Launch-BloodMoney-VR.cmd') '' '' '' 2
    Write-Output "Launch dispatch fixtures: $taskDispatchChecks PASS"
}finally{
    $taskExpectedParent=[IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd([char[]]'\/')
    if((Split-Path -Parent $taskDispatchFixture) -ne $taskExpectedParent -or
       (Split-Path -Leaf $taskDispatchFixture) -notmatch '^BloodMoneyVR-dispatch-tests-[0-9a-f]{32}$'){
        throw 'Refusing fixture cleanup outside the expected temporary path'
    }
    if(Test-Path -LiteralPath $taskDispatchFixture){Remove-Item -LiteralPath $taskDispatchFixture -Recurse -Force}
}
