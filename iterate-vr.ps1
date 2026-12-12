param(
    [Parameter(Mandatory=$true)][string]$BaseDirectory,
    [string]$OutputDirectory='', [string]$Since='', [string[]]$Test=@(),
    [string]$Toolchain='', [string]$CacheDirectory='.cache-vr',
    [string]$ReportDirectory='reports-vr', [int]$Jobs=4,
    [string]$GameExe=$env:VR_GAME_EXE, [switch]$Plan
)
$ErrorActionPreference='Stop'
$taskIterateArgs=@((Join-Path $PSScriptRoot 'scripts/iterate-vr.py'),
    '--base',$BaseDirectory,'--cache',$CacheDirectory,'--reports',$ReportDirectory,
    '--jobs',"$Jobs")
if($GameExe){$taskIterateArgs+=@('--game-exe',$GameExe)}
if($OutputDirectory){$taskIterateArgs+=@('--output',$OutputDirectory)}
if($Since){$taskIterateArgs+=@('--since',$Since)}
if($Toolchain){$taskIterateArgs+=@('--toolchain',$Toolchain)}
foreach($taskIterateTest in $Test){$taskIterateArgs+=@('--test',$taskIterateTest)}
if($Plan){$taskIterateArgs+='--plan'}
& (Get-Command python -ErrorAction Stop).Source @taskIterateArgs
if($LASTEXITCODE){throw "Iteration failed (exit $LASTEXITCODE). See $ReportDirectory/last.json."}
