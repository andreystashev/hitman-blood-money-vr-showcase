# Exercise the real manifest writer and package checker without loading a host,
# runtime, game or installer. Fake binaries remain inside a checked fixture.
$ErrorActionPreference='Stop'
$taskXRRoot=Split-Path -Parent $PSScriptRoot
$taskXRRelative='reports-vr/manifest-fixture-'+[Guid]::NewGuid().ToString('N')
$taskXRDirectory=[IO.Path]::GetFullPath((Join-Path $taskXRRoot $taskXRRelative))
$taskXRFiles=@('OpenXRVRHost.exe','openxr_loader.dll','OPENXR-LICENSE','JSONCPP-LICENSE')
$taskXRChecks=0
function Assert-XRPackage([bool]$Condition,[string]$Message){
    if(-not $Condition){throw "OpenXR package fixture: $Message"}
    $script:taskXRChecks++
}
try{
    New-Item -ItemType Directory -Path $taskXRDirectory|Out-Null
    foreach($taskXRFile in $taskXRFiles){[IO.File]::WriteAllText((Join-Path $taskXRDirectory $taskXRFile),('fixture '+$taskXRFile))}
    [IO.File]::WriteAllText((Join-Path $taskXRDirectory 'vr.ini'),"[VR]`r`nBackend=OpenXR`r`n")
    & (Join-Path $taskXRRoot 'write-vr-manifest.ps1') -OutputDirectory $taskXRRelative -ValidationScope 'Fixture'
    $taskXRManifestPath=Join-Path $taskXRDirectory 'build-manifest.json'
    $taskXRManifest=Get-Content -LiteralPath $taskXRManifestPath -Raw|ConvertFrom-Json
    Assert-XRPackage ($taskXRManifest.runtime.backend -eq 'OpenXR') 'runtime choice captured from INI'
    Assert-XRPackage ('OpenXR' -in $taskXRManifest.runtime.availableBackends) 'host availability recorded separately from validation'
    foreach($taskXRFile in $taskXRFiles){Assert-XRPackage ($taskXRFile -in $taskXRManifest.files.file) ('manifest includes '+$taskXRFile)}
    & (Join-Path $taskXRRoot 'Check-VR.ps1') -PackageOnly -PackageDirectory $taskXRRelative|Out-Null
    Assert-XRPackage $true 'complete group accepted'

    $taskXRNotice=Join-Path $taskXRDirectory 'OPENXR-LICENSE'
    $taskXRNoticeBytes=[IO.File]::ReadAllBytes($taskXRNotice)
    [IO.File]::WriteAllText($taskXRNotice,'tampered notice')
    $taskXRRejected=$false
    try{& (Join-Path $taskXRRoot 'Check-VR.ps1') -PackageOnly -PackageDirectory $taskXRRelative|Out-Null}catch{$taskXRRejected=$true}
    Assert-XRPackage $taskXRRejected 'third-party notice hash tampering refused'
    [IO.File]::WriteAllBytes($taskXRNotice,$taskXRNoticeBytes)

    $taskXRManifest.files=@($taskXRManifest.files|Where-Object {$_.file -ne 'JSONCPP-LICENSE'})
    $taskXRManifest|ConvertTo-Json -Depth 8|Set-Content -LiteralPath $taskXRManifestPath -Encoding UTF8
    $taskXRRejected=$false
    try{& (Join-Path $taskXRRoot 'Check-VR.ps1') -PackageOnly -PackageDirectory $taskXRRelative|Out-Null}catch{$taskXRRejected=$true}
    Assert-XRPackage $taskXRRejected 'partial declared OpenXR group refused'

    foreach($taskXRFile in $taskXRFiles){Remove-Item -LiteralPath (Join-Path $taskXRDirectory $taskXRFile)}
    & (Join-Path $taskXRRoot 'write-vr-manifest.ps1') -OutputDirectory $taskXRRelative -ValidationScope 'Fixture'
    & (Join-Path $taskXRRoot 'Check-VR.ps1') -PackageOnly -PackageDirectory $taskXRRelative|Out-Null
    Assert-XRPackage $true 'historical package without OpenXR group accepted'
    Write-Output "OpenXR package manifest/checker fixtures: $taskXRChecks PASS"
}finally{
    $taskXRExpected=[IO.Path]::GetFullPath((Join-Path $taskXRRoot 'reports-vr'))
    if((Split-Path -Parent $taskXRDirectory) -ne $taskXRExpected -or
        (Split-Path -Leaf $taskXRDirectory) -notmatch '^manifest-fixture-[0-9a-f]{32}$'){
        throw 'Refusing fixture cleanup outside its generated reports directory'
    }
    if(Test-Path -LiteralPath $taskXRDirectory){Remove-Item -LiteralPath $taskXRDirectory -Recurse -Force}
}
