# Builds Viewr into a single self-contained EXE.
#
#   .\build.ps1                 # run tests, then build build\Viewr.exe
#   .\build.ps1 -SkipTests      # build only
#   .\build.ps1 -DebugBuild     # unoptimised build with debug info
#   .\build.ps1 -CleanLibs      # rebuild the bundled LibRaw and libwebp too
#   .\build.ps1 -DevTools       # add the developer snapshot hook (see README)
#   .\build.ps1 -Output C:\Tools\Viewr.exe -Run
#
# LibRaw and libwebp are compiled once into build\libs and reused, so normal
# builds only compile Viewr's own sources.
[CmdletBinding()]
param(
    [switch]$SkipTests,
    [switch]$DebugBuild,
    [switch]$CleanLibs,
    # Adds developer-only hooks (the off-screen snapshot). Never for releases.
    [switch]$DevTools,
    [string]$Output = '',
    [switch]$Run
)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot

. (Join-Path $root 'scripts\vcenv.ps1')

if (-not $SkipTests) {
    & (Join-Path $root 'test\run-tests.ps1')
    if ($LASTEXITCODE -ne 0) { throw 'Tests failed; build aborted.' }
    Write-Host ''
}

Enter-MsvcEnvironment

$buildDir = Join-Path $root 'build'
$objDir = Join-Path $buildDir 'obj'
$libDir = Join-Path $buildDir 'libs'
New-Item -ItemType Directory -Force -Path $objDir, $libDir | Out-Null

$crt = if ($DebugBuild) { '/MTd' } else { '/MT' }
$flavour = if ($DebugBuild) { 'debug' } else { 'release' }

# Compiles a third-party library into a static .lib, unless it is already built.
function Build-Library {
    param([string]$Name, [string[]]$Sources, [string[]]$Flags)

    $lib = Join-Path $libDir "$Name-$flavour.lib"
    if ((Test-Path $lib) -and -not $CleanLibs) { return $lib }

    $libObj = Join-Path $libDir "obj-$Name-$flavour"
    if (Test-Path $libObj) { Remove-Item -Recurse -Force $libObj }
    New-Item -ItemType Directory -Force -Path $libObj | Out-Null

    Write-Host "Compiling $Name ($($Sources.Count) files, once)..." -ForegroundColor Cyan
    $log = Join-Path $libDir "$Name.log"
    $clArgs = @('/nologo', '/c', '/MP', '/W0', '/O2', '/EHsc', $crt, "/Fo:$libObj\") + $Flags + $Sources
    & cl.exe @clArgs > $log 2>&1
    if ($LASTEXITCODE -ne 0) {
        Get-Content $log | Select-Object -Last 30
        throw "Compiling $Name failed. Full log: $log"
    }
    $objects = Get-ChildItem $libObj -Filter '*.obj' | ForEach-Object { $_.FullName }
    & lib.exe /nologo "/OUT:$lib" @objects > $log 2>&1
    if ($LASTEXITCODE -ne 0) { throw "Linking $Name failed. Full log: $log" }
    Remove-Item -Recurse -Force $libObj
    return $lib
}

$librawRoot = Join-Path $root 'third_party\libraw'
$librawSources = Get-ChildItem (Join-Path $librawRoot 'src') -Recurse -Filter '*.cpp' |
    ForEach-Object { $_.FullName }
$libraw = Build-Library -Name 'libraw' -Sources $librawSources -Flags @(
    "/I$librawRoot", '/DLIBRAW_NODLL', '/DWIN32', '/D_CRT_SECURE_NO_WARNINGS', '/wd4005')

$webpRoot = Join-Path $root 'third_party\libwebp'
$webpSources = @('dec', 'dsp', 'utils', 'demux') | ForEach-Object {
    Get-ChildItem (Join-Path $webpRoot "src\$_") -Filter '*.c' | ForEach-Object { $_.FullName }
}
$webp = Build-Library -Name 'webp' -Sources $webpSources -Flags @(
    "/I$webpRoot", '/D_CRT_SECURE_NO_WARNINGS')

if (-not $Output) { $Output = Join-Path $buildDir 'Viewr.exe' }
$outputDir = Split-Path -Parent $Output
if ($outputDir -and -not (Test-Path $outputDir)) {
    New-Item -ItemType Directory -Force -Path $outputDir | Out-Null
}

$sources = @(Get-ChildItem (Join-Path $root 'src') -Filter '*.cpp' | ForEach-Object { $_.FullName })
$sources += @(Get-ChildItem (Join-Path $root 'src\core') -Filter '*.cpp' | ForEach-Object { $_.FullName })

$common = @(
    '/nologo', '/std:c++17', '/EHsc', '/W4', '/WX', '/permissive-', '/utf-8', '/MP',
    '/DUNICODE', '/D_UNICODE', '/DWIN32_LEAN_AND_MEAN', '/DNOMINMAX',
    '/DWINVER=0x0A00', '/D_WIN32_WINNT=0x0A00', '/DLIBRAW_NODLL',
    "/I$(Join-Path $root 'src')", "/I$librawRoot", "/I$webpRoot",
    # Third-party headers are not ours to fix.
    "/external:I$librawRoot", "/external:I$webpRoot", '/external:W0',
    "/Fo:$objDir\", "/Fe:$Output"
)

if ($DevTools) { $common += '/DVIEWR_DEVTOOLS' }

if ($DebugBuild) {
    $compileFlags = $common + @($crt, '/Od', '/Zi', "/Fd:$objDir\viewr.pdb")
    $linkFlags = @('/DEBUG')
} else {
    $compileFlags = $common + @($crt, '/O2', '/Oi', '/GL', '/Gy', '/fp:fast')
    $linkFlags = @('/LTCG', '/OPT:REF', '/OPT:ICF', '/RELEASE')
}

$libs = @(
    'user32.lib', 'gdi32.lib', 'shell32.lib', 'shlwapi.lib', 'advapi32.lib', 'dwmapi.lib',
    'uxtheme.lib', 'ole32.lib', 'oleaut32.lib', 'propsys.lib', 'windowscodecs.lib',
    'winhttp.lib', 'version.lib', 'comctl32.lib', 'winspool.lib', 'd2d1.lib', 'dwrite.lib', 'ws2_32.lib', $libraw, $webp
)

$link = @('/link', '/SUBSYSTEM:WINDOWS', '/MANIFEST:EMBED', '/MANIFESTUAC:NO',
          '/INCREMENTAL:NO') + $linkFlags + $libs

$resource = Join-Path $objDir 'viewr.res'
& rc.exe /nologo /fo $resource (Join-Path $root 'src\viewr.rc')
if ($LASTEXITCODE -ne 0) { throw "Resource compilation failed ($LASTEXITCODE)." }

Write-Host "Compiling $(Split-Path -Leaf $Output)..." -ForegroundColor Cyan
$log = Join-Path $buildDir 'build.log'
& cl.exe @compileFlags @sources $resource @link > $log 2>&1
$code = $LASTEXITCODE
Get-Content $log | Where-Object {
    $_ -notmatch '^\w[\w.]*\.cpp$' -and $_ -ne 'Generating Code...' -and $_ -notmatch '^\s*$'
}
if ($code -ne 0) { throw "Build failed ($code). Full log: $log" }

Get-ChildItem $objDir -Filter '*.obj' -ErrorAction SilentlyContinue | Remove-Item -Force

$exe = Get-Item $Output
Write-Host ''
Write-Host ("Built {0} ({1:N0} KB)" -f $exe.FullName, ($exe.Length / 1KB)) -ForegroundColor Green

if ($Run) { Start-Process -FilePath $exe.FullName }
