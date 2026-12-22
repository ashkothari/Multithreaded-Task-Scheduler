$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location -LiteralPath $root
& (Join-Path $PSScriptRoot 'build.ps1')
if ($LASTEXITCODE -ne 0) { throw 'Release build failed.' }

$python = Join-Path $root '.venv\bin\python.exe'
if (-not (Test-Path $python)) { throw 'Project .venv was not found. Create it and install ml/requirements.txt first.' }
$env:MPLCONFIGDIR = Join-Path $root '.cache\matplotlib'
New-Item -ItemType Directory -Path $env:MPLCONFIGDIR -Force | Out-Null
$build = Join-Path $root 'build'
$demo = Join-Path $build 'scheduler_demo.exe'
$benchmark = Join-Path $build 'scheduler_benchmark.exe'

& $demo --generate-training-data --training-csv 'results/training_data.csv' --data-dir 'workload_data/training'
if ($LASTEXITCODE -ne 0) { throw 'Training data collection failed.' }
& $python 'ml/train_model.py' --data 'results/training_data.csv' --model 'ml/model_coefficients.csv' --results-dir 'results'
if ($LASTEXITCODE -ne 0) { throw 'Model training or evaluation failed.' }
& $demo --verify-model --model 'ml/model_coefficients.csv' --cases 'results/prediction_cases.csv'
if ($LASTEXITCODE -ne 0) { throw 'C++/Python prediction consistency check failed.' }
& $benchmark --model 'ml/model_coefficients.csv' --data-dir 'workload_data/benchmark' --results-dir 'results'
if ($LASTEXITCODE -ne 0) { throw 'Scheduler benchmark failed.' }
& $python 'scripts/generate_plots.py' --results-dir 'results'
if ($LASTEXITCODE -ne 0) { throw 'Graph generation failed.' }
