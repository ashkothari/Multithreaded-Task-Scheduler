$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root
$out = Join-Path $root 'docs\graphs'
New-Item -ItemType Directory -Path $out -Force | Out-Null
$bench = @(Import-Csv 'results/file_processing/benchmark_medium.csv')

function New-BarSvg([string]$Title, [string]$Unit, [string[]]$Labels, [double[]]$Values, [string]$File) {
    $w = 960; $h = 430; $left = 90; $top = 70; $plotH = 270; $plotW = 820
    $maximum = ($Values | Measure-Object -Maximum).Maximum
    if ($maximum -le 0) { throw "No positive values for $Title" }
    $barWidth = [Math]::Min(74, [Math]::Floor($plotW / $Values.Count * 0.55))
    $step = $plotW / $Values.Count
    $body = @("<svg xmlns=`"http://www.w3.org/2000/svg`" width=`"$w`" height=`"$h`" viewBox=`"0 0 $w $h`">", '<rect width="100%" height="100%" fill="#f7f9fc"/>', "<text x=`"$left`" y=`"38`" font-family=`"Segoe UI,Arial`" font-size=`"24`" font-weight=`"700`" fill=`"#172b4d`">$([System.Security.SecurityElement]::Escape($Title))</text>", "<text x=`"$left`" y=`"58`" font-family=`"Segoe UI,Arial`" font-size=`"13`" fill=`"#52647b`">$([System.Security.SecurityElement]::Escape($Unit))</text>", "<line x1=`"$left`" y1=`"$($top+$plotH)`" x2=`"$($left+$plotW)`" y2=`"$($top+$plotH)`" stroke=`"#9aabc0`"/>")
    for ($i=0; $i -lt $Values.Count; ++$i) {
        $barH = $plotH * $Values[$i] / $maximum
        $x = $left + $step * $i + ($step - $barWidth)/2
        $y = $top + $plotH - $barH
        $label = [System.Security.SecurityElement]::Escape($Labels[$i])
        $body += "<rect x=`"$x`" y=`"$y`" width=`"$barWidth`" height=`"$barH`" rx=`"5`" fill=`"#2878b5`"/>"
        $body += "<text x=`"$($x+$barWidth/2)`" y=`"$($y-8)`" text-anchor=`"middle`" font-family=`"Segoe UI,Arial`" font-size=`"12`" fill=`"#20334d`">$([Math]::Round($Values[$i],2))</text>"
        $body += "<text x=`"$($left+$step*$i+$step/2)`" y=`"$($top+$plotH+24)`" text-anchor=`"middle`" font-family=`"Segoe UI,Arial`" font-size=`"12`" fill=`"#33465f`">$label</text>"
    }
    $body += '</svg>'
    [IO.File]::WriteAllText((Join-Path $out $File), ($body -join "`n"), [Text.UTF8Encoding]::new($false))
}

$labels = @($bench | ForEach-Object { if ($_.mode -eq 'sequential') { 'Sequential' } else { $_.mode.Replace('workers-','') + ' workers' } })
New-BarSvg 'File scan time by worker count' 'Median elapsed time (seconds); medium dataset' $labels @($bench | ForEach-Object {[double]$_.median_seconds}) 'execution-time.svg'
New-BarSvg 'File scan speedup' 'Sequential median / parallel median; medium dataset' $labels @($bench | ForEach-Object {[double]$_.speedup}) 'speedup.svg'
New-BarSvg 'Parallel efficiency' 'Speedup / worker count; medium dataset' $labels @($bench | ForEach-Object {[double]$_.parallel_efficiency}) 'efficiency.svg'
Write-Output "Generated three file-processing SVG charts in $out"
