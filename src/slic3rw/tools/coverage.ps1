# Copyright (c) 2026 liucl
# slic3rw is licensed under Mulan PSL v2.
# You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
# See the LICENSE file in src/slic3rw for the full text.
#
# Measures line coverage of the transport library from the unit suite.
#
# The acceptance criterion is stated per file, not as one blended number: a file that is 40% covered
# is not made acceptable by another file being 100%.
#
#   powershell -File src/slic3rw/tools/coverage.ps1 [-Jobs 8] [-Threshold 80]
#
# It configures F:\slic3rw-build with SLIC3RW_COVERAGE=ON (which adds /Zi /Od so the profiler can see
# every line), runs the suite under Microsoft.CodeCoverage.Console, and reads the XML back.

param([int]$Jobs = 8, [double]$Threshold = 80)

$ErrorActionPreference = 'Stop'

$msvc   = 'C:\Program Files\Microsoft Visual Studio\18\Enterprise\VC\Tools\MSVC\14.52.37025'
$sdk    = 'C:\Program Files (x86)\Windows Kits\10'
$sdkV   = '10.0.26100.0'
$cmake  = 'D:\Program Files\CMake\bin\cmake.exe'
$ninja  = 'F:\src\vcpkg\downloads\tools\ninja-1.13.2-windows\ninja.exe'
$console = 'C:\Program Files\Microsoft Visual Studio\18\Enterprise\Common7\IDE\Extensions\Microsoft\CodeCoverage.Console\Microsoft.CodeCoverage.Console.exe'

$src   = 'F:\src\orcaslicer\src\slic3rw\src\transport'
$repo  = 'F:\src\orcaslicer'
$build = 'F:\slic3rw-build'
$cov   = Join-Path $build 'cov'

$env:PATH = "$msvc\bin\Hostx64\x64;$sdk\bin\$sdkV\x64;$env:PATH"
$env:INCLUDE = "$msvc\include;$sdk\Include\$sdkV\ucrt;$sdk\Include\$sdkV\um;$sdk\Include\$sdkV\shared;$sdk\Include\$sdkV\winrt;$sdk\Include\$sdkV\cppwinrt"
$env:LIB = "$msvc\lib\x64;$sdk\Lib\$sdkV\ucrt\x64;$sdk\Lib\$sdkV\um\x64"

New-Item -ItemType Directory -Force -Path $build, $cov | Out-Null

& $cmake -S $src -B $build -G Ninja `
  "-DCMAKE_MAKE_PROGRAM=$($ninja -replace '\\','/')" `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_TOOLCHAIN_FILE=F:/src/vcpkg/scripts/buildsystems/vcpkg.cmake `
  -DVCPKG_INSTALLED_DIR=F:/vcpkg-orca `
  -DVCPKG_TARGET_TRIPLET=x64-windows `
  -DSLIC3RW_COVERAGE=ON *> (Join-Path $build 'configure.log')
if ($LASTEXITCODE -ne 0) { throw "configure failed; see $build\configure.log" }

& $ninja -C $build -j $Jobs *> (Join-Path $build 'build.log')
if ($LASTEXITCODE -ne 0) {
    Get-Content (Join-Path $build 'build.log') | Select-Object -Last 30
    throw 'build failed'
}

$xml = Join-Path $cov 'coverage.xml'
& $console collect --nologo -f xml -o $xml -- (Join-Path $build 'transport_tests.exe') | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'the suite failed; coverage of a failing run means nothing' }

[xml]$doc = Get-Content -LiteralPath $xml -Raw
$paths = @{}
foreach ($sf in $doc.results.modules.module.source_files.source_file) { $paths[[string]$sf.id] = [string]$sf.path }

# Line coverage per file, from the profiler's own line ranges. A line marked both covered and not
# covered counts as covered: it was executed at least once, which is what line coverage asks.
$lines = @{}
foreach ($fn in $doc.results.modules.module.functions.function) {
    foreach ($r in $fn.ranges.range) {
        $id = [string]$r.source_id
        if (-not $paths.ContainsKey($id)) { continue }
        $path = $paths[$id]
        if ($path -notmatch 'src[\\/]slic3rw[\\/]src[\\/]transport') { continue }
        if (-not $lines.ContainsKey($path)) { $lines[$path] = @{ hit = @{} ; miss = @{} } }
        foreach ($n in [int]$r.start_line..([int]$r.end_line)) {
            if ($r.covered -eq 'no') { $lines[$path].miss[$n] = $true } else { $lines[$path].hit[$n] = $true }
        }
    }
}

$rows = foreach ($path in $lines.Keys) {
    $hit = @($lines[$path].hit.Keys | Where-Object { -not $lines[$path].miss.ContainsKey($_) })
    $miss = @($lines[$path].miss.Keys | Where-Object { -not $lines[$path].hit.ContainsKey($_) })
    $total = $hit.Count + $miss.Count
    [pscustomobject]@{
        File    = $path.Replace("$repo\", '')
        Lines   = $total
        Covered = $hit.Count
        Percent = if ($total) { [math]::Round(100.0 * $hit.Count / $total, 1) } else { 100.0 }
    }
}

$rows | Sort-Object File | Format-Table -AutoSize

$totalLines = ($rows | Measure-Object Lines -Sum).Sum
$coveredLines = ($rows | Measure-Object Covered -Sum).Sum
$overall = if ($totalLines) { [math]::Round(100.0 * $coveredLines / $totalLines, 1) } else { 0 }
$below = @($rows | Where-Object { $_.Percent -lt $Threshold })

Write-Output ('overall: {0}% of {1} lines' -f $overall, $totalLines)
if ($below.Count) {
    Write-Output ('below {0}%: {1}' -f $Threshold, (($below | ForEach-Object { $_.File }) -join ', '))
    exit 1
}
Write-Output ('every file is at or above {0}%' -f $Threshold)
exit 0
