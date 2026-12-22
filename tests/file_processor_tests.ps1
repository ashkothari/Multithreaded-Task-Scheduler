$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$candidates = @($env:SCHEDULER_FILE_PROCESSOR, (Join-Path $root 'build\file_processor.exe'), (Join-Path $root 'build-debug\file_processor.exe'), (Join-Path $root 'build-final\file_processor.exe'), (Join-Path $root 'build-release-check\file_processor.exe'), (Join-Path $root 'file_processor.exe'), (Join-Path $root 'build\Release\file_processor.exe'))
$exe = $candidates | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $exe) { throw 'file_processor.exe was not found; build the project first.' }
$data = Join-Path $env:TEMP ('scheduler-file-processor-test-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path (Join-Path $data 'sub') -Force | Out-Null
[IO.File]::WriteAllText((Join-Path $data 'a one.txt'), "alpha beta`nneedle alpha`n")
Copy-Item (Join-Path $data 'a one.txt') (Join-Path $data 'sub\copy.txt')
[IO.File]::WriteAllText((Join-Path $data 'ignored.log'), 'needle')
[IO.File]::WriteAllText((Join-Path $data 'different.txt'), "alpha beta`nneedle gamma`n")
[IO.File]::WriteAllText((Join-Path $data 'empty.txt'), '')
[IO.File]::WriteAllText((Join-Path $data 'boundary.txt'), (('x' * 65533) + 'needle'))
$csv = Join-Path $data 'out.csv'; $json = Join-Path $data 'out.json'; $html = Join-Path $data 'out.html'
& $exe --input $data --threads 2 --duplicates --keyword needle --extensions .txt --report $html --export $csv
if ($LASTEXITCODE -ne 0) { throw 'CSV processing invocation failed' }
if ((Get-Content $csv).Count -ne 6) { throw 'extension filtering/CSV row count failed' }
if ((Import-Csv $csv | Measure-Object -Property matches -Sum).Sum -ne 4) { throw 'chunk-boundary keyword count failed' }
$htmlText = Get-Content -Raw $html
if (-not $htmlText.Contains('Exact duplicates') -or -not $htmlText.Contains('copy.txt') -or -not $htmlText.Contains('a one.txt')) { throw 'duplicate report check failed' }
& $exe --input $data --sequential --keyword needle --extensions .txt --export $json
if ($LASTEXITCODE -ne 0) { throw 'JSON processing invocation failed' }
$doc = Get-Content -Raw $json | ConvertFrom-Json
if ($doc.files.Count -ne 5 -or $doc.total_bytes -le 0) { throw 'JSON totals check failed' }
$csvRows = Import-Csv $csv | Sort-Object path
$jsonRows = $doc.files | Sort-Object path
for ($i = 0; $i -lt $csvRows.Count; ++$i) {
    if ($csvRows[$i].path -ne $jsonRows[$i].path -or [int]$csvRows[$i].words -ne [int]$jsonRows[$i].words -or [int]$csvRows[$i].matches -ne [int]$jsonRows[$i].matches) { throw 'parallel/sequential results differ' }
}
$empty = Join-Path $data 'empty-directory'; New-Item -ItemType Directory -Path $empty | Out-Null
& $exe --input $empty --sequential --report (Join-Path $empty 'empty.html')
if ($LASTEXITCODE -ne 0) { throw 'empty directory should be handled successfully' }
& $exe --input (Join-Path $data 'missing')
if ($LASTEXITCODE -ne 2) { throw 'invalid directory should return usage error' }
& $exe --input $data --threads 0
if ($LASTEXITCODE -ne 2) { throw 'zero thread count should return usage error' }
Write-Output 'File processor integration tests passed.'
Remove-Item -LiteralPath $data -Recurse -Force
