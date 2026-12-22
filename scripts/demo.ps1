$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location -LiteralPath $root
& (Join-Path $PSScriptRoot 'build.ps1')
if ($LASTEXITCODE -ne 0) { throw 'Build failed.' }

$build = Join-Path $root 'build'
& (Join-Path $build 'scheduler_demo.exe') --demo --policy fcfs --threads 4
if ($LASTEXITCODE -ne 0) { throw 'Scheduler demonstration failed.' }

$data = Join-Path $root 'workload_data\file_demo'
& (Join-Path $build 'dataset_generator.exe') small $data
if ($LASTEXITCODE -ne 0) { throw 'Sample dataset generation failed.' }
& (Join-Path $build 'file_processor.exe') --input $data --threads 4 --duplicates --keyword 'machine learning' --extensions .txt --report (Join-Path $root 'results\file_demo_report.html')
if ($LASTEXITCODE -ne 0) { throw 'File-processing demonstration failed.' }
