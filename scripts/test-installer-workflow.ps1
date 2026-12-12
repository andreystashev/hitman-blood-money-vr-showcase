# Contract fixtures: metadata/version handoff and side-effect-free preview.
# No compiler, installer, game or headset is started by this test.
$ErrorActionPreference='Stop'
$taskWorkflowRoot=Split-Path -Parent $PSScriptRoot
$taskWorkflowBuilder=Join-Path $taskWorkflowRoot 'build-installer.ps1'
$taskWorkflowFixture=[IO.Path]::GetFullPath((Join-Path ([IO.Path]::GetTempPath()) ('BloodMoneyVR-workflow-tests-'+[Guid]::NewGuid().ToString('N'))))
$taskWorkflowChecks=0
function Assert-Workflow([bool]$Condition,[string]$Message){
    if(-not $Condition){throw "Installer workflow fixture: $Message"}
    $script:taskWorkflowChecks++
}
try{
    $taskWorkflowPackage=Join-Path $taskWorkflowFixture 'tested arbitrary package'
    $taskWorkflowOutput=Join-Path $taskWorkflowFixture 'must not be created'
    $taskWorkflowManifest=Join-Path $taskWorkflowPackage 'build-manifest.json'
    New-Item -ItemType Directory -Path $taskWorkflowPackage | Out-Null
    [IO.File]::WriteAllText($taskWorkflowManifest,('{"version":"vr-dev-0.1.8.156-candidate","sourceCommit":"'+('a'*40)+'","sourceDirty":false,"files":[]}'))
    $taskWorkflowText=& $taskWorkflowBuilder -PackageDirectory $taskWorkflowPackage -OutputDirectory $taskWorkflowOutput -Plan
    $taskWorkflowPlan=($taskWorkflowText -join [Environment]::NewLine)|ConvertFrom-Json
    Assert-Workflow ($taskWorkflowPlan.version -eq '0.1.8.156') 'future version is read from manifest'
    Assert-Workflow ($taskWorkflowPlan.package -eq $taskWorkflowPackage) 'arbitrary package folder accepted'
    Assert-Workflow ($taskWorkflowPlan.profile.EndsWith('profiles\dev-0.1.8.156')) 'future profile selected without editing builder'
    Assert-Workflow (-not $taskWorkflowPlan.writesFiles -and -not(Test-Path -LiteralPath $taskWorkflowOutput)) 'preview creates no publication directory'

    # Cyrillic path is produced without relying on this PS1 source code page.
    $taskWorkflowCustom=Join-Path $taskWorkflowFixture ([string][char]0x041F+[char]0x0440+[char]0x043E+' profile')
    $taskWorkflowText=& $taskWorkflowBuilder -PackageDirectory $taskWorkflowManifest -ProfileDirectory $taskWorkflowCustom -Version '0.1.8.156' -OutputDirectory $taskWorkflowOutput -Plan
    $taskWorkflowPlan=($taskWorkflowText -join [Environment]::NewLine)|ConvertFrom-Json
    Assert-Workflow ($taskWorkflowPlan.package -eq $taskWorkflowPackage) 'manifest file accepted as input'
    Assert-Workflow ($taskWorkflowPlan.profile -eq $taskWorkflowCustom) 'explicit Unicode profile path retained'
    Assert-Workflow ($taskWorkflowPlan.version -eq '0.1.8.156') 'matching explicit version accepted'
    Assert-Workflow (-not(Test-Path -LiteralPath $taskWorkflowOutput)) 'second preview also writes nothing'

    $taskWorkflowRejected=$false
    try{& $taskWorkflowBuilder -PackageDirectory $taskWorkflowPackage -Version '0.1.8.155' -OutputDirectory $taskWorkflowOutput -Plan 2>$null|Out-Null}catch{$taskWorkflowRejected=$true}
    Assert-Workflow ($taskWorkflowRejected) 'explicit version mismatch refused'
    Assert-Workflow (-not(Test-Path -LiteralPath $taskWorkflowOutput)) 'refusal leaves no output'

    # Exercise native stdout JSON decoding for an actual Unicode package path.
    $taskWorkflowUnicodePackage=Join-Path $taskWorkflowFixture ([string][char]0x0418+[char]0x0433+[char]0x0440+[char]0x0430+' with spaces')
    New-Item -ItemType Directory -Path $taskWorkflowUnicodePackage|Out-Null
    Copy-Item -LiteralPath $taskWorkflowManifest -Destination $taskWorkflowUnicodePackage
    $taskWorkflowText=& $taskWorkflowBuilder -PackageDirectory $taskWorkflowUnicodePackage -OutputDirectory $taskWorkflowOutput -Plan
    $taskWorkflowPlan=($taskWorkflowText -join [Environment]::NewLine)|ConvertFrom-Json
    Assert-Workflow ($taskWorkflowPlan.package -eq $taskWorkflowUnicodePackage) 'Unicode package round-trips through native JSON handoff'
    Assert-Workflow (-not(Test-Path -LiteralPath $taskWorkflowOutput)) 'Unicode preview creates no output'
    $taskWorkflowUnicodeRoot=Join-Path $taskWorkflowFixture ([string][char]0x041F+[char]0x0440+[char]0x043E+' repository')
    New-Item -ItemType Directory -Path (Join-Path $taskWorkflowUnicodeRoot 'scripts')|Out-Null
    Copy-Item -LiteralPath $taskWorkflowBuilder -Destination $taskWorkflowUnicodeRoot
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'stage-installer.py') -Destination (Join-Path $taskWorkflowUnicodeRoot 'scripts')
    $taskWorkflowText=& (Join-Path $taskWorkflowUnicodeRoot 'build-installer.ps1') -PackageDirectory $taskWorkflowUnicodePackage -OutputDirectory $taskWorkflowOutput -Plan
    $taskWorkflowPlan=($taskWorkflowText -join [Environment]::NewLine)|ConvertFrom-Json
    Assert-Workflow ($taskWorkflowPlan.profile -eq (Join-Path $taskWorkflowUnicodeRoot 'profiles\dev-0.1.8.156')) 'Unicode checkout path survives Python/PowerShell boundary'
    Assert-Workflow (-not(Test-Path -LiteralPath $taskWorkflowOutput)) 'copied checkout preview also creates no output'
    Write-Output "Installer workflow fixtures: $taskWorkflowChecks PASS"
}finally{
    $taskExpectedParent=[IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd([char[]]'\/')
    if((Split-Path -Parent $taskWorkflowFixture) -ne $taskExpectedParent -or
        (Split-Path -Leaf $taskWorkflowFixture) -notmatch '^BloodMoneyVR-workflow-tests-[0-9a-f]{32}$'){
        throw 'Refusing workflow fixture cleanup outside its temporary path'
    }
    if(Test-Path -LiteralPath $taskWorkflowFixture){Remove-Item -LiteralPath $taskWorkflowFixture -Recurse -Force}
}
