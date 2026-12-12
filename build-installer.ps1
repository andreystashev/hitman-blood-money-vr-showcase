param(
    [Parameter(Position=0)][string]$PackageDirectory='',
    [string]$Version='',
    [string]$ProfileDirectory='',
    [string]$Compiler='',
    [string]$OutputDirectory='dist-installer',
    [ValidateSet('alpha','beta')][string]$ReleaseChannel='beta',
    [ValidateSet('Original','DXVK')][string]$DefaultRenderer='Original',
    [switch]$EnglishOnly,
    [switch]$Preview,
    [string]$Toolchain='',
    [ValidateRange(1,64)][int]$Jobs=4,
    [switch]$Plan,
    [switch]$Interactive
)
$ErrorActionPreference='Stop'
$taskInstallerRoot=$PSScriptRoot
$taskPython=(Get-Command python -ErrorAction Stop).Source
function Get-InstallerAbsolutePath([string]$Path){
    if([IO.Path]::IsPathRooted($Path)){return [IO.Path]::GetFullPath($Path)}
    return [IO.Path]::GetFullPath((Join-Path $taskInstallerRoot $Path))
}

# Worktrees can read the primary checkout's checked packages and toolchain.
$taskInstallerCommonRoot=$null
$taskInstallerGit=Get-Command git -ErrorAction SilentlyContinue
if($taskInstallerGit -and (Test-Path -LiteralPath (Join-Path $taskInstallerRoot '.git'))){
    $taskCommon=& $taskInstallerGit.Source -C $taskInstallerRoot rev-parse --git-common-dir
    if($LASTEXITCODE -ne 0){throw 'Cannot identify this Git worktree.'}
    $taskInstallerCommonRoot=Split-Path -Parent (Get-InstallerAbsolutePath ($taskCommon | Select-Object -First 1))
}
$taskInstallerRoots=@($taskInstallerRoot)
if($taskInstallerCommonRoot -and $taskInstallerCommonRoot -ne $taskInstallerRoot){$taskInstallerRoots+=$taskInstallerCommonRoot}
if(-not $PackageDirectory -and $Interactive){
    Add-Type -AssemblyName System.Windows.Forms
    $taskDialog=New-Object System.Windows.Forms.FolderBrowserDialog
    try{
        $taskDialog.Description='Select the checked mod package folder containing build-manifest.json'
        $taskDialog.ShowNewFolderButton=$false
        $taskDialog.SelectedPath=$taskInstallerRoots[-1]
        if($taskDialog.ShowDialog() -ne [System.Windows.Forms.DialogResult]::OK){Write-Output 'Build cancelled.';return}
        $PackageDirectory=$taskDialog.SelectedPath
    }finally{$taskDialog.Dispose()}
}
if(-not $PackageDirectory -and $Version){
    foreach($taskRoot in $taskInstallerRoots){
        $taskCandidate=Join-Path $taskRoot ('dist-vr-dev-'+$Version)
        if(Test-Path -LiteralPath (Join-Path $taskCandidate 'build-manifest.json') -PathType Leaf){$PackageDirectory=$taskCandidate;break}
    }
}
if(-not $PackageDirectory){throw 'Select a checked package: build-installer.ps1 -PackageDirectory <folder>. Its version is read automatically. Build-Installer.cmd opens a folder picker.'}
$PackageDirectory=Get-InstallerAbsolutePath $PackageDirectory
if(Test-Path -LiteralPath $PackageDirectory -PathType Leaf){
    if((Split-Path -Leaf $PackageDirectory) -ne 'build-manifest.json'){throw 'Select a package folder or its build-manifest.json.'}
    $PackageDirectory=Split-Path -Parent $PackageDirectory
}
$taskMetadataArgs=@((Join-Path $taskInstallerRoot 'scripts/stage-installer.py'),'--root',$taskInstallerRoot,'--package',$PackageDirectory,'--metadata')
if($Version){$taskMetadataArgs+=@('--version',$Version)}
$taskMetadataText=& $taskPython @taskMetadataArgs
if($LASTEXITCODE){throw 'Package metadata was rejected. No installer built.'}
$taskMetadata=($taskMetadataText -join [Environment]::NewLine)|ConvertFrom-Json
$taskRuntimeManifest=Get-Content -LiteralPath (Join-Path $PackageDirectory 'build-manifest.json') -Raw -Encoding UTF8|ConvertFrom-Json
$taskRuntimeManifestHash=(Get-FileHash -LiteralPath (Join-Path $PackageDirectory 'build-manifest.json') -Algorithm SHA256).Hash.ToLowerInvariant()
$Version=$taskMetadata.version
if($ProfileDirectory){$ProfileDirectory=Get-InstallerAbsolutePath $ProfileDirectory}
else{$ProfileDirectory=$taskMetadata.defaultProfileDirectory}

if($Compiler){$Compiler=Get-InstallerAbsolutePath $Compiler}
else{
    $taskCompilerCommand=Get-Command ISCC.exe -ErrorAction SilentlyContinue
    if($taskCompilerCommand){$Compiler=$taskCompilerCommand.Source}
    else{
        $taskCompilerCandidates=@($taskInstallerRoots|ForEach-Object {Join-Path $_ 'tools/InnoSetup/ISCC.exe'})
        foreach($taskPrograms in @($env:ProgramFiles,${env:ProgramFiles(x86)})){
            if($taskPrograms){foreach($taskEdition in @('Inno Setup 7','Inno Setup 6')){$taskCompilerCandidates+=Join-Path $taskPrograms ($taskEdition+'/ISCC.exe')}}
        }
        $Compiler=$taskCompilerCandidates|Where-Object {Test-Path -LiteralPath $_ -PathType Leaf}|Select-Object -First 1
    }
}
if(-not $Toolchain){$Toolchain=$env:VR_TOOLCHAIN}
if(-not $Toolchain){
    foreach($taskRoot in $taskInstallerRoots){
        $taskToolFolder=Join-Path $taskRoot 'tools'
        if(Test-Path -LiteralPath $taskToolFolder){
            $taskTool=Get-ChildItem -LiteralPath $taskToolFolder -Directory -Filter 'llvm-mingw*'|Sort-Object Name|Select-Object -First 1
            if($taskTool){$Toolchain=$taskTool.FullName;break}
        }
    }
}
if($Toolchain){$Toolchain=Get-InstallerAbsolutePath $Toolchain}
$taskStamp=[DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss-fff')+'-'+$PID
$taskBuildName=$Version+'-'+$taskStamp
$taskRelative=Join-Path 'build/installer' $taskBuildName
$taskStage=Join-Path $taskInstallerRoot $taskRelative
$taskLauncher=Join-Path $taskStage 'launcher'
$taskPayload=Join-Path $taskStage 'payload'
$taskPublish=Join-Path (Get-InstallerAbsolutePath $OutputDirectory) $taskBuildName
$taskInstallerSuffix=if($Preview){'-Preview-Setup.exe'}else{'-Setup.exe'}
$taskResult=Join-Path $taskPublish ('BloodMoneyVR-'+$Version+$taskInstallerSuffix)
$taskBuilderCommit=$null
$taskBuilderDirty=$null
if($taskInstallerGit -and (Test-Path -LiteralPath (Join-Path $taskInstallerRoot '.git'))){
    $taskBuilderCommit=(& $taskInstallerGit.Source -C $taskInstallerRoot rev-parse HEAD).Trim()
    if($LASTEXITCODE){throw 'Cannot read builder revision.'}
    $taskBuilderDirty=@(& $taskInstallerGit.Source -C $taskInstallerRoot status --porcelain).Count -ne 0
    if($LASTEXITCODE){throw 'Cannot read builder worktree status.'}
}
if($Plan){
    [ordered]@{version=$Version;package=$PackageDirectory;runtimeCommit=$taskMetadata.sourceCommit;
        profile=$ProfileDirectory;compiler=$Compiler;toolchain=$Toolchain;installer=$taskResult;
        builderCommit=$taskBuilderCommit;builderDirty=$taskBuilderDirty;defaultRenderer=$DefaultRenderer;writesFiles=$false}|ConvertTo-Json
    return
}
if(-not $Compiler -or -not(Test-Path -LiteralPath $Compiler -PathType Leaf)){throw 'Inno Setup compiler not found. Pass -Compiler <ISCC.exe> or install it in tools/InnoSetup.'}
if(-not $Toolchain -or -not(Test-Path -LiteralPath (Join-Path $Toolchain 'bin/i686-w64-mingw32-clang++.exe') -PathType Leaf)){throw 'LLVM-MinGW not found. Pass -Toolchain <folder> or set VR_TOOLCHAIN.'}
foreach($taskIni in @('camera.ini','vr.ini','hands.ini','reload.ini','mod.ini','weapon-grips.ini','grip-tuning.ini')){
    $taskIniPath=Join-Path $ProfileDirectory $taskIni
    if(-not(Test-Path -LiteralPath $taskIniPath -PathType Leaf) -or (Get-Item -LiteralPath $taskIniPath).Length -eq 0){
        throw "Missing release default: $taskIniPath. Create profiles/dev-$Version or pass -ProfileDirectory with all seven INIs."
    }
}

# These short guards do not rerun the game's Full/native/headset tests.
& $taskPython (Join-Path $taskInstallerRoot 'scripts/stage-installer_test.py')
if($LASTEXITCODE){throw 'Installer payload fixture checks failed.'}
$taskCheck=@{Action='Check';Test=@('installed.launcher-test.x86');BuildTarget=@('installed.launcher');
    OutputDirectory=(Join-Path $taskRelative 'launcher');Jobs=$Jobs;Toolchain=$Toolchain}
& (Join-Path $taskInstallerRoot 'dev-vr.ps1') @taskCheck
& $taskPython (Join-Path $taskInstallerRoot 'scripts/stage-installer.py') --root $taskInstallerRoot --package $PackageDirectory --launcher $taskLauncher --output $taskPayload --version $Version --profile-directory $ProfileDirectory
if($LASTEXITCODE){throw 'Installer payload validation failed; no installer compiled.'}
$taskFrozenManifest=Get-Content -LiteralPath (Join-Path $taskPayload 'payload-manifest.json') -Raw -Encoding UTF8|ConvertFrom-Json
if($taskFrozenManifest.sourceCommit -ne $taskMetadata.sourceCommit -or
    (Get-FileHash -LiteralPath (Join-Path $PackageDirectory 'build-manifest.json') -Algorithm SHA256).Hash.ToLowerInvariant() -ne $taskRuntimeManifestHash){
    throw 'The source package changed while being packaged. Choose a completed build and retry.'
}
if(Test-Path -LiteralPath $taskPublish){throw 'Output already exists; previous installer will not be overwritten.'}
New-Item -ItemType Directory -Path $taskPublish | Out-Null
$taskCompilerArguments=@(('/DPayloadDir='+$taskPayload), ('/DModVersion='+$Version),
    ('/DOutputDir='+$taskPublish), ('/DDefaultRenderer='+$DefaultRenderer))
if($Preview){$taskCompilerArguments+='/DInstallerPreview'}
$taskCompilerArguments+=(Join-Path $taskInstallerRoot 'installer/BloodMoneyVR.iss')
& $Compiler @taskCompilerArguments
if($LASTEXITCODE){throw "Inno Setup compilation failed. Staging kept at $taskPayload"}
if(-not(Test-Path -LiteralPath $taskResult -PathType Leaf)){throw "Compiler did not produce the installer: $taskResult"}
$taskHash=(Get-FileHash -LiteralPath $taskResult -Algorithm SHA256).Hash.ToLowerInvariant()
$taskUtf8=New-Object System.Text.UTF8Encoding($false)
[IO.File]::WriteAllText(($taskResult+'.sha256'),($taskHash+'  '+(Split-Path -Leaf $taskResult)+[Environment]::NewLine),$taskUtf8)
Copy-Item -LiteralPath (Join-Path $taskPayload 'payload-manifest.json') -Destination $taskPublish
$taskReport=[ordered]@{formatVersion=1;builtUtc=[DateTime]::UtcNow.ToString('o');version=$Version;
    runtimeCommit=$taskMetadata.sourceCommit;runtimeDirty=$taskRuntimeManifest.sourceDirty;builderCommit=$taskBuilderCommit;builderDirty=$taskBuilderDirty;
    packageDirectory=$PackageDirectory;packageManifestSha256=$taskRuntimeManifestHash;
    profileDirectory=$ProfileDirectory;defaultRenderer=$DefaultRenderer;preview=[bool]$Preview;compiler=$Compiler;compilerFileVersion=(Get-Item -LiteralPath $Compiler).VersionInfo.FileVersion;
    compilerSha256=(Get-FileHash -LiteralPath $Compiler -Algorithm SHA256).Hash.ToLowerInvariant();
    toolchain=$Toolchain;payloadDirectory=$taskPayload;checks=@('payload-fixtures','installed-launcher','runtime-file-hashes');
    installer=(Split-Path -Leaf $taskResult);bytes=(Get-Item -LiteralPath $taskResult).Length;sha256=$taskHash}
[IO.File]::WriteAllText((Join-Path $taskPublish 'build-report.json'),($taskReport|ConvertTo-Json -Depth 5),$taskUtf8)
if(-not $Preview){
    $taskPublicArgs=@((Join-Path $taskInstallerRoot 'scripts/stage-public-release.py'), '--installer',$taskResult,
        '--payload',$taskPayload,'--output',(Join-Path $taskPublish 'publish'),'--channel',$ReleaseChannel)
    if($EnglishOnly){$taskPublicArgs+='--english-only'}
    $taskPublicNotes=Join-Path $taskInstallerRoot 'CHANGELOG.md'
    if(Test-Path -LiteralPath $taskPublicNotes -PathType Leaf){$taskPublicArgs+=@('--notes',$taskPublicNotes)}
    & $taskPython @taskPublicArgs
    if($LASTEXITCODE){throw 'Installer compiled, but public artifact staging failed. Keep private build reports local.'}
}
Write-Output "Installer: $taskResult"
Write-Output "SHA256: $taskHash"
Write-Output "Build report: $(Join-Path $taskPublish 'build-report.json')"
