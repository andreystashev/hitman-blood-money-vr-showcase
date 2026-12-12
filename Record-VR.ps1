param([ValidateSet('left','right')][string]$Eye='left', [ValidateRange(1,60)][int]$Fps=60,
    [ValidateSet('natural','raw')][string]$View='natural', [ValidateRange(50,120)][double]$HorizontalFov=90,
    [int]$GamePid=0, [string]$Output='', [double]$Seconds=0,
    [string]$AudioDevice='', [switch]$ListAudioDevices, [switch]$NoAudio,
    [ValidateSet('1080p','2160p')][string]$Resolution='1080p',
    [ValidateSet('auto','cpu','nvenc')][string]$Encoder, [string]$Ffmpeg='',
    [switch]$Immediate)
$ErrorActionPreference='Stop'
$taskImmediate=$Immediate -or $Seconds -gt 0
if($taskImmediate -and -not $GamePid -and -not $ListAudioDevices){
    $taskGames=@(Get-Process -Name HitmanBloodMoney -ErrorAction SilentlyContinue)
    if($taskGames.Count -ne 1){throw 'Start the VR game first, or specify -GamePid.'}
    $GamePid=$taskGames[0].Id
}
$taskRecorder=Join-Path $PSScriptRoot 'scripts/record-vr.py'
if(-not(Test-Path -LiteralPath $taskRecorder)){$taskRecorder=Join-Path $PSScriptRoot 'record-vr.py'}
$taskRecordArgs=@($taskRecorder,'--eye',$Eye,'--fps',"$Fps",'--seconds',$Seconds.ToString([Globalization.CultureInfo]::InvariantCulture),'--view',$View,'--horizontal-fov',$HorizontalFov.ToString([Globalization.CultureInfo]::InvariantCulture))
$taskRecordArgs+=@('--resolution',$Resolution)
if($Encoder){$taskRecordArgs+=@('--encoder',$Encoder)}
if($Ffmpeg){$taskRecordArgs+=@('--ffmpeg',$Ffmpeg)}
if($GamePid){$taskRecordArgs+=@('--pid',"$GamePid")}
if(-not $taskImmediate -and -not $ListAudioDevices){$taskRecordArgs+='--hotkeys'}
if($Output){$taskRecordArgs+=@('--output',$Output)}
if($AudioDevice){$taskRecordArgs+=@('--audio-device',$AudioDevice)}
if($ListAudioDevices){$taskRecordArgs+='--list-audio-devices'}
if($NoAudio){$taskRecordArgs+='--no-audio'}
& python @taskRecordArgs
if($LASTEXITCODE){throw 'Recording failed; see the message above.'}
