# Builds the Windows release: x64, with the Visual C++ runtime linked in so
# nothing else needs installing. Leaves the renamed plugins in
# build-release\stage\.
#
#   powershell -ExecutionPolicy Bypass -File scripts\package_release.ps1
#
# Building with PROCRUSTES_INSTALL_PLUGINS off leaves the installed plugins alone.

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
$build = Join-Path $root 'build-release'
$stage = Join-Path $build 'stage'

function Invoke-Checked {
    # $args[1..0] would count down and pass the command to itself
    if ($args.Count -gt 1) { & $args[0] $args[1..($args.Count - 1)] } else { & $args[0] }
    if ($LASTEXITCODE -ne 0) { throw "$($args[0]) failed with exit code $LASTEXITCODE" }
}

Invoke-Checked cmake -S $root -B $build -G 'Visual Studio 17 2022' -A x64 `
    -DYUP_DIR="$root/yup" `
    -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded -DSMTG_USE_STATIC_CRT=ON `
    -DPROCRUSTES_INSTALL_PLUGINS=OFF -DPROCRUSTES_BUILD_TESTS=ON
Invoke-Checked cmake --build $build --config Release --parallel

# The release passes the unit tests before it is staged
Invoke-Checked (Join-Path $build 'Release\procrustes_tests.exe')

if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory $stage | Out-Null

$vst3 = Join-Path $stage 'ProcrustesTimbre.vst3'
Copy-Item -Recurse (Join-Path $build 'VST3\Release\ProcrustesTimbre.vst3') $vst3

Copy-Item (Join-Path $build 'CLAP\Release\ProcrustesTimbre.clap') (Join-Path $stage 'ProcrustesTimbre.clap')
Copy-Item (Join-Path $build 'Release\ProcrustesTimbre.exe') (Join-Path $stage 'ProcrustesTimbre.exe')

Write-Host "Staged in $stage"
