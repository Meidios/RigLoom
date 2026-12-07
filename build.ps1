[CmdletBinding()]
param(
    [string]$BuildDirectory = (Join-Path $env:LOCALAPPDATA 'SnapshotToolBuild'),
    [string]$CMake = 'cmake',
    [string]$JuceSource,
    [string]$FstSource,
    [switch]$Installer,
    [string]$InnoCompiler,
    [string]$InnoUnpacker = 'innounp.exe',
    [string]$Python = 'python',
    [string]$EbuSource
)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
function Get-SourceRevision {
    $revision = git -C $root rev-parse --verify HEAD
    if ($LASTEXITCODE) { throw 'Installer builds require a Git checkout.' }
    $pending = git -C $root status --porcelain --untracked-files=all -- . ':!TODO.md'
    if ($LASTEXITCODE -or $pending) { throw "Commit pending release inputs first: $pending" }
    return $revision
}
if ($Installer) {
    $revision = Get-SourceRevision
    $version = (Get-Content -Raw -LiteralPath (Join-Path $root 'VERSION')).Trim()
    if ($version -notmatch '^\d+\.\d+\.\d+$') { throw 'Expected a numeric release version.' }
    $tag = git -C $root tag --list "v$version"
    if ($LASTEXITCODE -or $tag) { throw "Select an unreleased VERSION before building v$version." }
    if (Test-Path -LiteralPath "$root/releases/RigLoom-$version-win-x64-Setup.exe") {
        throw "An installer for $version already exists. Archive it before rebuilding."
    }
    $InnoUnpacker = (Get-Command $InnoUnpacker -CommandType Application -ErrorAction Stop).Source
}
$arguments = @('-S', $root, '-B', $BuildDirectory, '-G', 'Visual Studio 17 2022', '-A', 'x64')
if ($JuceSource) { $arguments += "-DFETCHCONTENT_SOURCE_DIR_JUCE=$JuceSource" }
if ($FstSource) { $arguments += "-DFETCHCONTENT_SOURCE_DIR_FST=$FstSource" }
if ($EbuSource) { $arguments += "-DFETCHCONTENT_SOURCE_DIR_EBUMETER=$EbuSource" }
if ($Installer) { $arguments += '-DSNAPSHOT_BUILD_TESTS=ON' }
& $CMake @arguments
if ($LASTEXITCODE) { throw "CMake configuration failed ($LASTEXITCODE)." }
$target = if ($Installer) { 'SnapshotModulationTests' } else { 'SnapshotRecall_VST3' }
& $CMake --build $BuildDirectory --config Release --target $target -- /m:4 /nologo
if ($LASTEXITCODE) { throw "Native build failed ($LASTEXITCODE)." }
$bundle = Join-Path $BuildDirectory 'SnapshotRecall_artefacts/Release/VST3/RigLoom.vst3'
$destination = Join-Path $root 'dist/RigLoom.vst3'
# Stage into a fresh directory so removed files cannot survive an incremental copy.
$stage = Join-Path $root ('dist/.stage-' + [guid]::NewGuid().ToString('N'))
[IO.Directory]::CreateDirectory($stage) | Out-Null
Copy-Item -LiteralPath $bundle -Destination $stage -Recurse
$resources = Join-Path $stage 'RigLoom.vst3/Contents/Resources'
Copy-Item -LiteralPath "$root/licenses", "$root/dist/Factory" -Destination $resources -Recurse -Force
if (Test-Path -LiteralPath $destination) {
    $previous = Join-Path $root ('dist/.previous-' + [guid]::NewGuid().ToString('N'))
    # Cloud-synced directories can carry a non-link reparse tag. Reject redirects only.
    if ((Resolve-Path -LiteralPath $destination).Path -ne [IO.Path]::GetFullPath("$root/dist/RigLoom.vst3") -or
        (Get-Item -LiteralPath $destination).LinkType) {
        throw 'Unexpected bundle destination.'
    }
    Move-Item -LiteralPath $destination -Destination $previous
    Write-Host "Previous bundle retained at $previous"
}
Move-Item -LiteralPath "$stage/RigLoom.vst3" -Destination $destination
[IO.Directory]::Delete($stage)
Copy-Item -LiteralPath (Join-Path $root 'licenses') -Destination (Join-Path $root 'dist') -Recurse -Force
$examples = [IO.Directory]::CreateDirectory((Join-Path $root 'dist/Examples')).FullName
Copy-Item -Path (Join-Path $root 'examples/*.vspst') -Destination $examples -Force
Write-Host "Plug-in: $destination"
if ($Installer) {
    if (-not $InnoCompiler) {
        $search = @(
            (Get-Command ISCC.exe -ErrorAction SilentlyContinue).Source
            (Join-Path $env:LOCALAPPDATA 'Programs/Inno Setup 6/ISCC.exe')
            (Join-Path ${env:ProgramFiles(x86)} 'Inno Setup 6/ISCC.exe')
        )
        $InnoCompiler = $search | Where-Object { $_ -and (Test-Path -LiteralPath $_) } | Select-Object -First 1
    }
    if (-not $InnoCompiler) { throw 'Install Inno Setup 6 or specify -InnoCompiler.' }
    if ((Get-SourceRevision) -ne $revision) { throw 'Source changed during build.' }
    $probe = Join-Path $BuildDirectory 'Release/SnapshotModulationTests.exe'
    & $InnoCompiler "/DAppVer=$version" (Join-Path $root 'installer/RigLoom.iss')
    if ($LASTEXITCODE) { throw "Installer build failed ($LASTEXITCODE)." }
    & $Python -B "$root/tests/ReleaseArtifacts.py" $destination $revision $InnoUnpacker $probe
    if ($LASTEXITCODE) { throw 'Release artifact verification failed. Do not publish.' }
}
