# Builds the NaraGame editor (NaraGame.exe) and its companion NaraGamePlayer.exe.
# The NaraGame target depends on NaraGamePlayer, so one build produces both.
#
# Usage:
#   .\scripts\build-editor.ps1                 # Release build
#   .\scripts\build-editor.ps1 -Config Debug   # Debug build
#   .\scripts\build-editor.ps1 -Clean          # delete the build dir first
#   .\scripts\build-editor.ps1 -Run            # build, then launch the editor
[CmdletBinding()]
param(
    [ValidateSet('Release', 'Debug', 'RelWithDebInfo')]
    [string]$Config = 'Release',
    [switch]$Clean,
    [switch]$Run
)

$ErrorActionPreference = 'Stop'

$root     = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$buildDir = Join-Path $root 'build\windows-x64'   # same dir AGENTS.md / README use
$exePath  = Join-Path $buildDir "bin\$Config\NaraGame.exe"
$playerExe = Join-Path $buildDir "bin\$Config\NaraGamePlayer.exe"

function Find-CMake {
    $cmd = Get-Command cmake -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }

    # Fall back to the CMake bundled with Visual Studio 2022.
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path $vswhere) {
        $vsPath = & $vswhere -latest -products * -requires Microsoft.Component.MSBuild -property installationPath
        if ($vsPath) {
            $bundled = Join-Path $vsPath 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
            if (Test-Path $bundled) { return $bundled }
        }
    }
    throw 'cmake not found. Install CMake or Visual Studio 2022 with the "C++ CMake tools" component.'
}

# The editor's ImGui dependency is a git submodule; without it CMake silently skips the editor.
if (-not (Test-Path (Join-Path $root 'third_party\imgui\imgui.h'))) {
    throw "third_party/imgui is empty. Run: git submodule update --init --recursive"
}
if (-not (Test-Path (Join-Path $root 'third_party\lua\lua.h'))) {
    throw "third_party/lua is empty. Run: git submodule update --init --recursive"
}

$cmake = Find-CMake
Write-Host "Using cmake: $cmake"

if ($Clean -and (Test-Path $buildDir)) {
    Write-Host "Removing $buildDir"
    Remove-Item -Recurse -Force $buildDir
}

Write-Host "== Configure ($Config) =="
& $cmake -S $root -B $buildDir
if ($LASTEXITCODE -ne 0) { throw "cmake configure failed (exit $LASTEXITCODE)" }

Write-Host "== Build NaraGame ($Config) =="
& $cmake --build $buildDir --config $Config --target NaraGame
if ($LASTEXITCODE -ne 0) { throw "cmake build failed (exit $LASTEXITCODE)" }

foreach ($exe in @($exePath, $playerExe)) {
    if (-not (Test-Path $exe)) { throw "Build reported success but output is missing: $exe" }
}

Write-Host ''
Write-Host "Editor : $exePath"
Write-Host "Player : $playerExe"

if ($Run) {
    Start-Process -FilePath $exePath -WorkingDirectory (Split-Path $exePath)
}
