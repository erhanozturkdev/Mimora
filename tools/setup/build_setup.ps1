# Builds build/setup/Mimora-Setup.exe. Needs what the build needs, and Inno Setup 6 or 7.
#
#     powershell -File tools/setup/build_setup.ps1 -Library D:\mimora-library
#
# The folder has the ready voices, characters and the speech encoder, which are not in the
# repository: voices\deep, voices\high, avatars, encoder.onnx. -Trial makes a setup that only
# unpacks, to try it without touching the cameras of this computer.
param([Parameter(Mandatory)][string]$Library, [switch]$Trial)
$ErrorActionPreference = 'Stop'

function Invoke-Tool([string]$Program, [string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE) { throw "$Program failed with code $LASTEXITCODE" }
}

$source = (Resolve-Path "$PSScriptRoot\..\..").Path
$build = "$source\build\windows"
$stage = "$source\build\setup\files"
$version = [regex]::Match((Get-Content "$source\CMakeLists.txt" -Raw), 'VERSION (\d+\.\d+\.\d+)').Groups[1].Value
$compiler = 7, 6 | ForEach-Object {
    "$env:LOCALAPPDATA\Programs\Inno Setup $_\ISCC.exe", "$env:ProgramFiles\Inno Setup $_\ISCC.exe",
    "${env:ProgramFiles(x86)}\Inno Setup $_\ISCC.exe"
} | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $compiler) { throw 'Inno Setup was not found' }
foreach ($needed in 'encoder.onnx', 'voices\deep', 'voices\high', 'avatars') {
    if (-not (Test-Path "$Library\$needed")) { throw "Missing in the library: $needed" }
}

Push-Location $source
try {
    Invoke-Tool cmake '--preset', 'windows'
    Invoke-Tool cmake '--build', '--preset', 'windows', '--parallel'
    if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
    Invoke-Tool cmake '--install', $build, '--config', 'Release', '--prefix', $stage
    $deploy = Get-ChildItem "$build\vcpkg_installed" -Recurse -Filter windeployqt.exe | Select-Object -First 1
    Invoke-Tool $deploy.FullName '--release', '--no-translations', '--no-compiler-runtime', "$stage\mimora.exe"
    foreach ($part in 'encoder.onnx', 'voices', 'avatars', 'SOURCES.txt') {
        if (Test-Path "$Library\$part") { Copy-Item "$Library\$part" "$stage\library" -Recurse -Force }
    }
    $options = @('/Q', "/DStage=$stage", "/DSource=$source", "/DOutput=$source\build\setup", "/DVersion=$version")
    if ($Trial) { $options += '/DTrial', '/FMimora-Trial' }
    Invoke-Tool $compiler ($options + "$PSScriptRoot\mimora.iss")
}
finally { Pop-Location }
Get-ChildItem "$source\build\setup\*.exe" | ForEach-Object { '{0}  {1:N0} MB' -f $_.Name, ($_.Length / 1MB) }
