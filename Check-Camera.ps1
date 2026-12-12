$ErrorActionPreference = 'Stop'
function Resolve-CameraLog([string]$Name){
    $taskPath=Join-Path $PSScriptRoot ('logs/'+$Name)
    if(Test-Path -LiteralPath $taskPath -PathType Leaf){return $taskPath}
    return Join-Path $PSScriptRoot $Name
}
$meta = $true
$ini = Join-Path $PSScriptRoot 'camera.ini'
if (Test-Path -LiteralPath $ini) { $meta = -not (Select-String -LiteralPath $ini -Pattern '^\s*Backend\s*=\s*SteamVR\s*$' -Quiet) }
Write-Host 'Headset check (does not launch the game):'
if ($meta) { & "$PSScriptRoot/MetaHeadTracking.exe" --seconds 2 }
else { & "$PSScriptRoot/LaunchCamera.exe" --check-vr }
Write-Host "Probe exit code: $LASTEXITCODE"
Write-Host ''
$process = Get-Process HitmanBloodMoney -ErrorAction SilentlyContinue
if (-not $process) { Write-Host 'Game is closed. Status below is from the last session.' }
$statusPath = Resolve-CameraLog 'camera-status.json'
if (Test-Path -LiteralPath $statusPath) {
    $status = Get-Content -LiteralPath $statusPath -Raw | ConvertFrom-Json
    if (-not $process -or $status.pid -notin @($process.Id)) { Write-Host 'Recorded status does not belong to an active game process.' }
    $status | Format-List
}
$logPath = Resolve-CameraLog 'camera.log'
if (Test-Path -LiteralPath $logPath) { Get-Content -LiteralPath $logPath -Tail 12 }
$hostStatus = Resolve-CameraLog 'BloodMoneyVR-status.json'
if (Test-Path -LiteralPath $hostStatus) {
    Write-Host 'Native Meta renderer status (check host/game PIDs for freshness):'
    Get-Content -LiteralPath $hostStatus -Raw | ConvertFrom-Json | Format-List
}
$hostLog = Resolve-CameraLog 'BloodMoneyVR.log'
if (Test-Path -LiteralPath $hostLog) { Get-Content -LiteralPath $hostLog -Tail 8 }
