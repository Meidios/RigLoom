[CmdletBinding()]
param(
    [string]$BuildDirectory = (Join-Path $env:LOCALAPPDATA 'SnapshotToolBuild'),
    [string]$CMake = 'cmake',
    [string]$JuceSource,
    [string]$FstSource,
    [switch]$Installer,
    [string]$InnoCompiler
)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$arguments = @('-S', $root, '-B', $BuildDirectory, '-G', 'Visual Studio 17 2022', '-A', 'x64')
if ($JuceSource) { $arguments += "-DFETCHCONTENT_SOURCE_DIR_JUCE=$JuceSource" }
if ($FstSource) { $arguments += "-DFETCHCONTENT_SOURCE_DIR_FST=$FstSource" }
& $CMake @arguments
if ($LASTEXITCODE) { throw "CMake configuration failed ($LASTEXITCODE)." }
& $CMake --build $BuildDirectory --config Release --target SnapshotEngine SnapshotRecall_VST3 -- /m /nologo
if ($LASTEXITCODE) { throw "Native build failed ($LASTEXITCODE)." }
$bundle = Join-Path $BuildDirectory 'SnapshotRecall_artefacts/Release/VST3/RigLoom.vst3'
$destination = Join-Path $root 'dist/RigLoom.vst3'
[IO.Directory]::CreateDirectory($destination) | Out-Null
Copy-Item -Path "$bundle/*" -Destination $destination -Recurse -Force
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
    $version = (Get-Content -Raw -LiteralPath (Join-Path $root 'VERSION')).Trim()
    & $InnoCompiler "/DAppVer=$version" (Join-Path $root 'installer/RigLoom.iss')
    if ($LASTEXITCODE) { throw "Installer build failed ($LASTEXITCODE)." }
}

