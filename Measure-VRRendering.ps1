param(
    [ValidateRange(5,300)][int]$Seconds = 30,
    [string]$OutputPath = 'vr-rendering.csv'
)
$ErrorActionPreference = 'Stop'
function Resolve-RenderStatus([string]$Name){
    $taskLogStatus=Join-Path $PSScriptRoot ('logs/'+$Name)
    if(Test-Path -LiteralPath $taskLogStatus -PathType Leaf){return $taskLogStatus}
    return Join-Path $PSScriptRoot $Name
}
$taskRenderRows = [System.Collections.Generic.List[object]]::new()
$taskRenderUntil = [DateTime]::UtcNow.AddSeconds($Seconds)
Write-Host 'Sampling current capture/host status; keep the same gameplay scene running.'
while ([DateTime]::UtcNow -lt $taskRenderUntil) {
    try {
        $taskRenderCamera = Get-Content -LiteralPath (Resolve-RenderStatus 'camera-status.json') -Raw | ConvertFrom-Json
        $taskRenderHost = Get-Content -LiteralPath (Resolve-RenderStatus 'BloodMoneyVR-status.json') -Raw | ConvertFrom-Json
        $taskRenderHands=$null
        try {$taskRenderHands=Get-Content -LiteralPath (Resolve-RenderStatus 'hands-status.json') -Raw | ConvertFrom-Json} catch {}
        if($taskRenderHands -and $taskRenderHands.pid -ne $taskRenderCamera.pid){$taskRenderHands=$null}
        $taskRenderGame = Get-Process -Id $taskRenderHost.gamePid -ErrorAction SilentlyContinue
        $taskRenderHostProcess = Get-Process -Id $taskRenderHost.hostPid -ErrorAction SilentlyContinue
        $taskRenderRecent = (Get-Item -LiteralPath (Resolve-RenderStatus 'BloodMoneyVR-status.json')).LastWriteTimeUtc -gt [DateTime]::UtcNow.AddSeconds(-3)
        if ($taskRenderGame -and $taskRenderHostProcess -and $taskRenderCamera.pid -eq $taskRenderHost.gamePid -and $taskRenderRecent -and $null -ne $taskRenderCamera.captureFastPath -and $null -ne $taskRenderHost.observedLeftHz) {
            $taskRenderRows.Add([pscustomobject]@{
                TimeUtc = [DateTime]::UtcNow.ToString('o')
                GamePid = $taskRenderHost.gamePid
                FastPath = $taskRenderCamera.captureFastPath
                Mode = $taskRenderHost.renderMode
                CaptureHz = $taskRenderCamera.captureHz
                LeftHz = $taskRenderHost.observedLeftHz
                RightHz = $taskRenderHost.observedRightHz
                SubmitHz = $taskRenderHost.hostSubmitHz
                CaptureMeanMs = $taskRenderCamera.captureCpuMeanMs
                ReadbackMeanMs = $taskRenderCamera.readbackCpuMeanMs
                PublishMeanMs = $taskRenderCamera.normalizePublishCpuMeanMs
                IpcReadMeanMs = $taskRenderHost.ipcReadCpuMeanMs
                UploadMeanMs = $taskRenderHost.uploadCpuMeanMs
                SubmitMeanMs = $taskRenderHost.submitCpuMeanMs
                PairGapMs = $taskRenderHost.stereoCaptureGapMs
                LeftAgeMs = $taskRenderHost.leftFrameAgeMs
                RightAgeMs = $taskRenderHost.rightFrameAgeMs
                DirectReadbacks = $taskRenderCamera.directReadbacks
                BorrowedFrames = $taskRenderCamera.borrowedFrames
                CaptureFailures = $taskRenderCamera.captureFailures
                GameFocused = $taskRenderCamera.gameFocused
                TrackingFresh = $taskRenderHands.interactionTrackingFresh
                InteractionRecentMs = $taskRenderHands.runtimeCosts.gameplay.recentMs
                InteractionPeakMs = $taskRenderHands.runtimeCosts.gameplay.peakMs
                NativeAdapterRecentMs = $taskRenderHands.runtimeCosts.nativeAdapter.recentMs
                BodyPreviewRecentMs = $taskRenderHands.runtimeCosts.bodyPreview.recentMs
                LootRecentMs = $taskRenderHands.runtimeCosts.loot.recentMs
                ActionsRecentMs = $taskRenderHands.runtimeCosts.actions.recentMs
                ActionsPeakMs = $taskRenderHands.runtimeCosts.actions.peakMs
                BodyPreviewPeakMs = $taskRenderHands.runtimeCosts.bodyPreview.peakMs
                LootPeakMs = $taskRenderHands.runtimeCosts.loot.peakMs
                HandContactRecentMs = $taskRenderHands.runtimeCosts.handContact.recentMs
                HandContactPeakMs = $taskRenderHands.runtimeCosts.handContact.peakMs
                TickIntervalRecentMs = $taskRenderHands.runtimeCosts.tickInterval.recentMs
                BodyActorsVisited = $taskRenderHands.bodySearch.previewActors
                BodyPhysicsInspections = $taskRenderHands.bodySearch.physicsInspections
                LootSpills = $taskRenderHands.lootSearch.spills
                ActionNativeLookups = $taskRenderHands.actionSearch.nativeLookups
                ActionFallbacks = $taskRenderHands.actionSearch.fallbacks
                ActionGeneratedLists = $taskRenderHands.actionSearch.generatedLists
                OutlineSnapshotReads = $taskRenderCamera.pickupOutlineSnapshotReads
                OutlineSnapshotReuses = $taskRenderCamera.pickupOutlineSnapshotReuses
                PostFilterHistorySuppressed = $taskRenderCamera.postFilterTemporalSuppressed
            })
        }
    } catch {
        # Host JSON may be between truncate and write; skip this sample.
        Write-Verbose $_.Exception.Message
    }
    Start-Sleep -Milliseconds 1000
}
if ($taskRenderRows.Count -eq 0) { throw 'No current status samples matched running game and host processes.' }
$taskRenderRows | Export-Csv -LiteralPath $OutputPath -NoTypeInformation -Encoding UTF8
Write-Host "Recorded $($taskRenderRows.Count) samples to $OutputPath"
