param(
    [ValidateSet('Build','Test','Check','List')][string]$Action='Check',
    [string[]]$Module=@('Full'), [string[]]$Test=@(),
    [string]$OutputDirectory='dist-vr-dev', [string]$CacheDirectory='.cache-vr',
    [string]$ReportDirectory='reports-vr', [string]$Toolchain='',
    [ValidateRange(1,64)][int]$Jobs=4, [ValidateRange(1,3600)][int]$TimeoutSeconds=120,
    [switch]$Changed, [string]$Since='', [string]$FailedReport='',
    [switch]$Force, [switch]$Plan,
    [string]$GameExe=$env:VR_GAME_EXE,
    [string[]]$BuildTarget=@()
)
$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot 'scripts/vr-package.ps1')
if($Action -ne 'List' -and -not $Plan){Assert-VRPackageIdle (Join-Path $PSScriptRoot $OutputDirectory)}
$taskPython=Get-Command python -ErrorAction Stop
$taskArguments=@((Join-Path $PSScriptRoot 'scripts/vr-dev.py'), $Action.ToLowerInvariant(),
    '--output',$OutputDirectory,'--cache',$CacheDirectory,'--reports',$ReportDirectory,
    '--jobs',"$Jobs",'--timeout',"$TimeoutSeconds")
if($GameExe){$taskArguments+=@('--game-exe',$GameExe)}
foreach($taskModule in $Module){$taskArguments+=@('--module',$taskModule)}
foreach($taskTest in $Test){$taskArguments+=@('--test',$taskTest)}
foreach($taskTarget in $BuildTarget){$taskArguments+=@('--build-target',$taskTarget)}
if($Changed){$taskArguments+='--changed'}
if($Since){$taskArguments+=@('--since',$Since)}
if($FailedReport){$taskArguments+=@('--failed',$FailedReport)}
if($Force){$taskArguments+='--force'}
if($Plan){$taskArguments+='--plan'}
if($Toolchain){$taskArguments+=@('--toolchain',$Toolchain)}
& $taskPython.Source @taskArguments
if($LASTEXITCODE){throw "VR $Action failed (exit $LASTEXITCODE). See $ReportDirectory/last.txt and the per-test logs."}
