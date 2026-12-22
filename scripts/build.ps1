$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root
$cmake = (Get-Command cmake -ErrorAction SilentlyContinue).Source
if (-not $cmake) { throw 'CMake was not found. Install CMake or add it to PATH.' }
$compiler = (Get-Command g++ -ErrorAction SilentlyContinue).Source
if (-not $compiler) { throw 'GCC was not found. Add the MSYS2 UCRT64 bin directory to PATH.' }
& $cmake -G Ninja -S . -B build -DCMAKE_BUILD_TYPE=Release "-DCMAKE_CXX_COMPILER=$compiler"
if ($LASTEXITCODE -ne 0) { throw 'CMake configure failed' }
& $cmake --build build --config Release
if ($LASTEXITCODE -ne 0) { throw 'Build failed' }
