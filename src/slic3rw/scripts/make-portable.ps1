# Copyright (c) 2026 liucl
# slic3rw is licensed under Mulan PSL v2.
#
# Builds the portable ("green") package: a folder someone can unzip anywhere and run by
# double-clicking slic3rw_studio.exe. Nothing is installed, nothing is registered, and the only
# machine-level dependency is the WebView2 runtime that Windows already ships with Edge — the shell
# detects it and opens Microsoft's download page if it is missing, rather than fetching anything.
#
# The layout it produces is the layout the binaries look for:
#
#   slic3rw-portable\
#     slic3rw_studio.exe        the shell (window + WebView2)
#     slic3rw_slicer.exe        the slicing service; the shell finds it next to itself
#     *.dll                     the service's runtime, beside it for the Windows loader
#     WebView2Loader.dll        the shell's loader
#     web\dist\                 the workbench bundle the service serves
#     resources\                profiles, fonts, shaders, textures, i18n
#     samples\                  a model to try
#     README.md, NOTICE.md, LICENSE, LICENSE-AGPL-3.0.txt
#
# Usage:
#   pwsh -NoProfile -File src\slic3rw\scripts\make-portable.ps1
#   pwsh -NoProfile -File src\slic3rw\scripts\make-portable.ps1 -Out D:\dist\slic3rw -NoZip

param(
    [string] $Out = 'F:\orca-build\portable\slic3rw-体验版',
    [string] $Build = 'F:\orca-build',
    [string] $Repo = 'F:\src\orcaslicer',
    [switch] $NoZip
)

$ErrorActionPreference = 'Stop'

function Step($text) { Write-Host "== $text" }

$slicerExe = Join-Path $Build 'src\slic3rw\slicer\slic3rw_slicer.exe'
$studioExe = Join-Path $Build 'src\slic3rw\src\studio\slic3rw_studio.exe'
$dist      = Join-Path $Repo 'src\slic3rw\web\dist'
$loader    = Join-Path $Build 'ui_check\WebView2Loader.dll'

foreach ($path in @($slicerExe, $studioExe, (Join-Path $dist 'index.html'), $loader)) {
    if (-not (Test-Path -LiteralPath $path)) { throw "missing build output: $path" }
}

Step "clean $Out"
if (Test-Path -LiteralPath $Out) { Remove-Item -LiteralPath $Out -Recurse -Force }
New-Item -ItemType Directory -Path $Out -Force | Out-Null

Step 'shell and service'
Copy-Item -LiteralPath $studioExe -Destination $Out
Copy-Item -LiteralPath $slicerExe -Destination $Out
Copy-Item -LiteralPath $loader -Destination $Out
# The service's own runtime, whatever the build produced: copying the directory keeps a new
# dependency from being silently forgotten the first time one is added.
Get-ChildItem -LiteralPath (Split-Path $slicerExe) -Filter *.dll | Copy-Item -Destination $Out

Step 'workbench bundle'
New-Item -ItemType Directory -Path (Join-Path $Out 'web') -Force | Out-Null
Copy-Item -LiteralPath $dist -Destination (Join-Path $Out 'web\dist') -Recurse

Step 'resources'
# Everything except the HMS catalogue: 108 MB of Bambu-specific help images the workbench never
# shows. Keeping the rest means profiles, fonts, shaders and every translation stay exactly as the
# build expects them, with no per-file guessing.
$resources = Join-Path $Out 'resources'
New-Item -ItemType Directory -Path $resources -Force | Out-Null
Get-ChildItem -LiteralPath (Join-Path $Repo 'resources') -Directory |
    Where-Object { $_.Name -ne 'hms' } |
    ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination $resources -Recurse }
Get-ChildItem -LiteralPath (Join-Path $Repo 'resources') -File |
    Copy-Item -Destination $resources

Step 'sample model'
$samples = Join-Path $Out 'samples'
New-Item -ItemType Directory -Path $samples -Force | Out-Null
Copy-Item -LiteralPath (Join-Path $Repo 'resources\calib\temperature_tower\belt_temp_provino_unit.stl') -Destination $samples
Copy-Item -LiteralPath (Join-Path $Repo 'resources\calib\temperature_tower\belt_temp_tower_240_210.stl') -Destination $samples -ErrorAction SilentlyContinue
Copy-Item -LiteralPath (Join-Path $Repo 'resources\calib\filament_flow\Orca-LinearFlow.3mf') -Destination $samples -ErrorAction SilentlyContinue

Step 'licence and notice'
Copy-Item -LiteralPath (Join-Path $Repo 'src\slic3rw\LICENSE') -Destination (Join-Path $Out 'LICENSE')
Copy-Item -LiteralPath (Join-Path $Repo 'LICENSE.txt') -Destination (Join-Path $Out 'LICENSE-AGPL-3.0.txt')
Copy-Item -LiteralPath (Join-Path $Repo 'src\slic3rw\docs\portable\NOTICE.md') -Destination $Out

Step 'readme'
Copy-Item -LiteralPath (Join-Path $Repo 'src\slic3rw\docs\portable\README-体验版.md') -Destination (Join-Path $Out 'README.md')

$size = [math]::Round((Get-ChildItem -LiteralPath $Out -Recurse -File | Measure-Object Length -Sum).Sum / 1MB, 1)
Step "done: $Out ($size MB)"

if (-not $NoZip) {
    $zip = "$Out.zip"
    if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip -Force }
    Step "zip: $zip"
    # tar ships with Windows and handles a few hundred MB without the memory cliff Compress-Archive
    # has on the same input.
    & tar.exe -a -c -f $zip -C (Split-Path $Out) (Split-Path $Out -Leaf)
    if ($LASTEXITCODE -ne 0) { throw "tar failed with $LASTEXITCODE" }
    $zipSize = [math]::Round((Get-Item -LiteralPath $zip).Length / 1MB, 1)
    Step "zip done: $zip ($zipSize MB)"
}
