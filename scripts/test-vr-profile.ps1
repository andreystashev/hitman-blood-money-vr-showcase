# Portable filesystem fixtures for package defaults; no builds or game.
$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot 'vr-package.ps1')
$taskProfileFixture=[IO.Path]::GetFullPath((Join-Path ([IO.Path]::GetTempPath()) ('BloodMoneyVR-profile-tests-'+[Guid]::NewGuid().ToString('N'))))
$taskProfileTestCount=0
$taskProfileIniNames=@('camera.ini','vr.ini','hands.ini','reload.ini','mod.ini','weapon-grips.ini','grip-tuning.ini')
function Assert-ProfileFixture([bool]$Condition,[string]$Message){
    if(-not $Condition){throw "Profile fixture failed: $Message"}
    $script:taskProfileTestCount++
}
function New-ProfileFixture([string]$Version){
    $taskProfileFixtureSource=Join-Path $taskProfileFixture ('profiles/dev-'+$Version)
    New-Item -ItemType Directory -Path $taskProfileFixtureSource -Force | Out-Null
    foreach($taskProfileFixtureName in $taskProfileIniNames){
        [IO.File]::WriteAllText((Join-Path $taskProfileFixtureSource $taskProfileFixtureName),"; $Version $taskProfileFixtureName`r`n[Fixture]`r`nEnabled=1`r`n")
    }
    return $taskProfileFixtureSource
}
try{
    New-Item -ItemType Directory -Path $taskProfileFixture | Out-Null
    $taskProfileFuture=New-ProfileFixture '0.1.8.156'
    # Extra files in the defaults directory must not enter the package.
    [IO.File]::WriteAllText((Join-Path $taskProfileFuture 'developer.log'),'not a default')
    $taskProfileFutureOutput=Join-Path $taskProfileFixture 'nested/dist-vr-dev-0.1.8.156'
    Initialize-VRDevProfile $taskProfileFixture ($taskProfileFutureOutput+[IO.Path]::DirectorySeparatorChar)
    Assert-ProfileFixture (@(Get-ChildItem -LiteralPath $taskProfileFutureOutput -File).Count -eq 7) 'new version receives exactly seven defaults'
    foreach($taskProfileName in $taskProfileIniNames){
        Assert-ProfileFixture ((Get-FileHash -LiteralPath (Join-Path $taskProfileFuture $taskProfileName)).Hash -eq
            (Get-FileHash -LiteralPath (Join-Path $taskProfileFutureOutput $taskProfileName)).Hash) ('future profile copied: '+$taskProfileName)
    }

    $taskProfileEdited=Join-Path $taskProfileFutureOutput 'hands.ini'
    [IO.File]::WriteAllText($taskProfileEdited,"[User]`r`nKeep=1`r`n")
    $taskProfileEditedHash=(Get-FileHash -LiteralPath $taskProfileEdited).Hash
    $taskProfileMarker=Join-Path $taskProfileFutureOutput 'keep-user-file.txt'
    [IO.File]::WriteAllText($taskProfileMarker,'keep')
    Remove-Item -LiteralPath (Join-Path $taskProfileFutureOutput 'vr.ini')
    Initialize-VRDevProfile $taskProfileFixture $taskProfileFutureOutput
    Assert-ProfileFixture ((Get-FileHash -LiteralPath $taskProfileEdited).Hash -eq $taskProfileEditedHash) 'rebuild preserves edited INI bytes'
    Assert-ProfileFixture ([IO.File]::ReadAllText($taskProfileMarker) -eq 'keep') 'rebuild preserves unrelated files'
    Assert-ProfileFixture ((Get-FileHash -LiteralPath (Join-Path $taskProfileFutureOutput 'vr.ini')).Hash -eq
        (Get-FileHash -LiteralPath (Join-Path $taskProfileFuture 'vr.ini')).Hash) 'rebuild restores missing INI'
    Assert-ProfileFixture ([IO.File]::ReadAllText((Join-Path $taskProfileFuture 'hands.ini')).Contains('0.1.8.156')) 'profile source remains unchanged'

    $taskProfilePromoted=New-ProfileFixture '0.1.8.181'
    $taskProfileMainOutput=Join-Path $taskProfileFixture 'dist-vr-main'
    Initialize-VRDevProfile $taskProfileFixture $taskProfileMainOutput
    Assert-ProfileFixture (@(Get-ChildItem -LiteralPath $taskProfileMainOutput -File).Count -eq 7) 'main receives exactly seven promoted defaults'
    foreach($taskProfileName in $taskProfileIniNames){
        Assert-ProfileFixture ((Get-FileHash -LiteralPath (Join-Path $taskProfilePromoted $taskProfileName)).Hash -eq
            (Get-FileHash -LiteralPath (Join-Path $taskProfileMainOutput $taskProfileName)).Hash) ('promoted default copied: '+$taskProfileName)
    }
    $taskProfileMainEdited=Join-Path $taskProfileMainOutput 'hands.ini'
    [IO.File]::WriteAllText($taskProfileMainEdited,"[User]`r`nKeepMain=1`r`n")
    $taskProfileMainHash=(Get-FileHash -LiteralPath $taskProfileMainEdited).Hash
    Remove-Item -LiteralPath (Join-Path $taskProfileMainOutput 'vr.ini')
    Initialize-VRDevProfile $taskProfileFixture $taskProfileMainOutput
    Assert-ProfileFixture ((Get-FileHash -LiteralPath $taskProfileMainEdited).Hash -eq $taskProfileMainHash) 'main rebuild preserves edited INI bytes'
    Assert-ProfileFixture ((Get-FileHash -LiteralPath (Join-Path $taskProfileMainOutput 'vr.ini')).Hash -eq
        (Get-FileHash -LiteralPath (Join-Path $taskProfilePromoted 'vr.ini')).Hash) 'main rebuild restores missing promoted INI'

    $taskProfileLegacy=New-ProfileFixture '0.1.8.155'
    $taskProfileLegacyOutput=Join-Path $taskProfileFixture 'dist-vr-dev-0.1.8.155'
    Initialize-VRDevProfile $taskProfileFixture $taskProfileLegacyOutput
    Assert-ProfileFixture ((Get-FileHash -LiteralPath (Join-Path $taskProfileLegacyOutput 'mod.ini')).Hash -eq
        (Get-FileHash -LiteralPath (Join-Path $taskProfileLegacy 'mod.ini')).Hash) 'existing .155 behavior preserved'

    $taskProfileMissingOutput=Join-Path $taskProfileFixture 'dist-vr-dev-0.1.8.157'
    $taskProfileRefused=$false
    try{Initialize-VRDevProfile $taskProfileFixture $taskProfileMissingOutput}catch{
        $taskProfileRefused=$_.Exception.Message.Contains('profiles') -and $_.Exception.Message.Contains('0.1.8.157')
    }
    Assert-ProfileFixture $taskProfileRefused 'unknown profile explains required version'
    Assert-ProfileFixture (-not(Test-Path -LiteralPath $taskProfileMissingOutput)) 'unknown profile creates no output'

    $taskProfileIncomplete=New-ProfileFixture '0.1.8.158'
    Remove-Item -LiteralPath (Join-Path $taskProfileIncomplete 'mod.ini')
    $taskProfileIncompleteOutput=Join-Path $taskProfileFixture 'dist-vr-dev-0.1.8.158'
    $taskProfileRefused=$false
    try{Initialize-VRDevProfile $taskProfileFixture $taskProfileIncompleteOutput}catch{
        $taskProfileRefused=$_.Exception.Message.Contains('mod.ini')
    }
    Assert-ProfileFixture $taskProfileRefused 'incomplete profile identifies missing INI'
    Assert-ProfileFixture (-not(Test-Path -LiteralPath $taskProfileIncompleteOutput)) 'incomplete profile creates no output'

    $taskProfileEmpty=New-ProfileFixture '0.1.8.159'
    [IO.File]::WriteAllText((Join-Path $taskProfileEmpty 'camera.ini'),'')
    $taskProfileEmptyOutput=Join-Path $taskProfileFixture 'dist-vr-dev-0.1.8.159'
    $taskProfileRefused=$false
    try{Initialize-VRDevProfile $taskProfileFixture $taskProfileEmptyOutput}catch{$taskProfileRefused=$true}
    Assert-ProfileFixture ($taskProfileRefused -and -not(Test-Path -LiteralPath $taskProfileEmptyOutput)) 'empty default refused before output'

    foreach($taskProfilePreviewName in @('dist-vr-preview-camera','dist-vr-dev-0.1.8.160-preview','dist-vr-main-0.1.8.161')){
        $taskProfilePreviewOutput=Join-Path $taskProfileFixture $taskProfilePreviewName
        Initialize-VRDevProfile $taskProfileFixture $taskProfilePreviewOutput
        Assert-ProfileFixture (-not(Test-Path -LiteralPath $taskProfilePreviewOutput)) ('other package behavior preserved: '+$taskProfilePreviewName)
    }
    Write-Output "Package profile fixtures: $taskProfileTestCount PASS"
}finally{
    # Remove only this newly created fixture under the system temporary folder.
    $taskProfileExpectedParent=[IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd([char[]]'\/')
    if((Split-Path -Parent $taskProfileFixture) -ne $taskProfileExpectedParent -or
        (Split-Path -Leaf $taskProfileFixture) -notmatch '^BloodMoneyVR-profile-tests-[0-9a-f]{32}$'){
        throw 'Refusing fixture cleanup outside the expected temporary path'
    }
    if(Test-Path -LiteralPath $taskProfileFixture){Remove-Item -LiteralPath $taskProfileFixture -Recurse -Force}
}
