$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location -LiteralPath $root
$cmake = (Get-Command cmake -ErrorAction SilentlyContinue).Source
if (-not $cmake) { throw 'CMake was not found. Install CMake or add it to PATH.' }
$compiler = (Get-Command g++ -ErrorAction SilentlyContinue).Source
if (-not $compiler) { throw 'GCC was not found. Add the MSYS2 UCRT64 bin directory to PATH.' }

$build = Join-Path $root 'build-debug'
& $cmake -G Ninja -S . -B $build -DCMAKE_BUILD_TYPE=Debug "-DCMAKE_CXX_COMPILER=$compiler"
if ($LASTEXITCODE -ne 0) { throw 'CMake configure failed.' }
& $cmake --build $build --parallel 4
if ($LASTEXITCODE -ne 0) { throw 'Build failed.' }

$env:SCHEDULER_FILE_PROCESSOR = Join-Path $build 'file_processor.exe'
$env:MPLCONFIGDIR = Join-Path $root '.cache\matplotlib'
New-Item -ItemType Directory -Path $env:MPLCONFIGDIR -Force | Out-Null
$ctest = Join-Path (Split-Path $cmake) 'ctest.exe'
& $ctest --test-dir $build --output-on-failure
if ($LASTEXITCODE -ne 0) { throw 'CTest failed.' }

$python = Join-Path $root '.venv\bin\python.exe'
if (Test-Path $python) {
    & $python -m unittest discover -s ml -p 'test_*.py' -v
    if ($LASTEXITCODE -ne 0) { throw 'Python ML tests failed.' }
} else {
    Write-Warning 'Python ML unit tests skipped because .venv is missing. Follow README ML setup instructions.'
}
