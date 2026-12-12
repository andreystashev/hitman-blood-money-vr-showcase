param([string[]]$Module=@('Full'),[string[]]$Test=@(),[switch]$Changed,[string]$Since='',
    [string]$FailedReport='', [int]$Jobs=4,[int]$TimeoutSeconds=120,
    [string]$OutputDirectory='dist-vr-dev',[string]$CacheDirectory='.cache-vr',
    [string]$ReportDirectory='reports-vr',[string]$Toolchain='',[switch]$Force,[switch]$Plan,
    [string]$GameExe=$env:VR_GAME_EXE)
$ErrorActionPreference='Stop'
& (Join-Path $PSScriptRoot 'dev-vr.ps1') -Action Test @PSBoundParameters
