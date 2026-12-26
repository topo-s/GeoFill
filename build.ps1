param(
    [Parameter(Mandatory=$true)][string]$QtRoot,
    [switch]$PluginOnly
)
$ErrorActionPreference = 'Stop'
$revision = '4ae45f25db668da301c77ac6456909683d30ff55'
$qt = (Resolve-Path -LiteralPath $QtRoot).Path
if (!(Test-Path "$qt\lib\cmake\Qt6\Qt6Config.cmake")) { throw "Qt 6 MSVC x64 missing in $qt" }
$env:Path = "$qt\bin;$env:Path"
$work = Join-Path $PSScriptRoot 'work'
$cc = Join-Path $work 'cc'
$build = Join-Path $work 'build'
$install = Join-Path $work 'install'
function Invoke-GeoFillTool {
    param([string]$Program, [string[]]$Arguments)
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Program failed ($LASTEXITCODE)" }
}
New-Item -ItemType Directory -Force -Path $work | Out-Null
if (!(Test-Path $cc)) {
    Invoke-GeoFillTool git @('init', $cc)
    Invoke-GeoFillTool git @('-C',$cc,'remote','add','origin','https://github.com/CloudCompare/CloudCompare.git')
    Invoke-GeoFillTool git @('-C',$cc,'fetch','--depth','1','origin',$revision)
    Invoke-GeoFillTool git @('-C',$cc,'checkout','--detach',$revision)
}
$head = & git -C $cc rev-parse HEAD
if ($LASTEXITCODE -ne 0 -or $head -ne $revision) { throw 'Unexpected revision. Rename the work directory and try again.' }
Invoke-GeoFillTool git @('-C',$cc,'submodule','update','--init','--recursive','--jobs','4')
$dst = Join-Path $cc 'plugins\private\GeoFill'
New-Item -ItemType Directory -Force -Path $dst | Out-Null
foreach ($item in @('GeoFill.cpp','GeoFill.h','Grid.h','Denoise.h','WallFilter.h','Survey.h','Inspect.h','GeoFill.qrc','CMakeLists.txt','info.json','icon.svg')) {
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot $item) -Destination $dst -Force
}
Invoke-GeoFillTool cmake @('-S',$cc,'-B',$build,'-G','Visual Studio 17 2022','-A','x64',"-DCMAKE_PREFIX_PATH=$qt","-DCMAKE_INSTALL_PREFIX=$install",'-DCMAKE_POLICY_VERSION_MINIMUM=3.5','-DPLUGIN_STANDARD_GEOFILL=ON','-DPLUGIN_IO_QCORE=ON','-DOPTION_BUILD_CCVIEWER=OFF')
if ($PluginOnly) {
    Invoke-GeoFillTool cmake @('--build',$build,'--config','Release','--target','GeoFill','--parallel','3')
    $dll = Get-ChildItem -Path $build -Recurse -Filter 'GeoFill.dll' | Select-Object -First 1
    if (!$dll) { throw 'Missing plugin DLL' }
    Copy-Item -LiteralPath $dll.FullName -Destination $work -Force
} else {
    Invoke-GeoFillTool cmake @('--build',$build,'--config','Release','--parallel','3')
    Invoke-GeoFillTool cmake @('--install',$build,'--config','Release')
    if (!(Test-Path "$install\CloudCompare\plugins\GeoFill.dll")) { throw 'Check plugin installation path' }
    Write-Host "Start $install\CloudCompare\CloudCompare.exe"
}
