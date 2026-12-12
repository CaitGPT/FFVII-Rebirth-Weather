param(
    [string]$BuildDirectory = (Join-Path (Split-Path $PSScriptRoot -Parent) 'build\builder'),
    [string]$Source = $PSScriptRoot,
    [int]$Jobs = 1
)
# Builds WeatherFoliageBuilder.exe (statically linked; needs dxcompiler.dll and dxil.dll at run time only).
# CMake comes from tools\build-config.local.json ("cmake", the same file native\Build.ps1 uses) when present,
# else from PATH. The output is build\builder\Release\WeatherFoliageBuilder.exe.
$ErrorActionPreference = 'Stop'
$cmake = 'cmake'
$configPath = Join-Path (Split-Path $PSScriptRoot -Parent) 'tools\build-config.local.json'
if (Test-Path -LiteralPath $configPath) {
    $config = Get-Content -LiteralPath $configPath -Raw | ConvertFrom-Json
    if ($config.cmake) { $cmake = $config.cmake }
}
New-Item -ItemType Directory -Force $BuildDirectory | Out-Null
& $cmake -S $Source -B $BuildDirectory -G 'Visual Studio 17 2022' -A x64
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed with exit code $LASTEXITCODE" }
& $cmake --build $BuildDirectory --config Release -- "/m:$Jobs" /nodeReuse:false
if ($LASTEXITCODE -ne 0) { throw "CMake build failed with exit code $LASTEXITCODE" }
$exe = Join-Path $BuildDirectory 'Release\WeatherFoliageBuilder.exe'
if (-not (Test-Path -LiteralPath $exe)) { throw "Build did not produce $exe" }
Get-FileHash -Algorithm SHA256 -LiteralPath $exe
