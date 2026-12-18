# Builds and runs the test suite for Viewr's platform-free core.
# Usage: .\test\run-tests.ps1 [-Filter Exif] [-KeepIntermediate]
[CmdletBinding()]
param(
    [string]$Filter = '',
    [switch]$KeepIntermediate
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

. (Join-Path $root 'scripts\vcenv.ps1')
Enter-MsvcEnvironment

$outDir = Join-Path $root 'build\test'
New-Item -ItemType Directory -Force -Path $outDir | Out-Null

$sources = @(Get-ChildItem (Join-Path $root 'src\core') -Filter '*.cpp' | ForEach-Object { $_.FullName })
$sources += (Get-ChildItem (Join-Path $root 'test') -Filter '*.cpp' | ForEach-Object { $_.FullName })

$exe = Join-Path $outDir 'viewrtests.exe'

Write-Host 'Compiling tests...' -ForegroundColor Cyan
$clArgs = @(
    '/nologo', '/std:c++17', '/EHsc', '/W4', '/WX', '/wd4100', '/O2', '/MT', '/utf-8',
    '/DUNICODE', '/D_UNICODE', '/D_CRT_SECURE_NO_WARNINGS',
    "/Fo:$outDir\", "/Fe:$exe"
) + $sources

$log = Join-Path $outDir 'build.log'
& cl.exe @clArgs > $log 2>&1
$buildCode = $LASTEXITCODE
Get-Content $log | Where-Object { $_ -notmatch '^\w[\w.]*\.cpp$' -and $_ -ne 'Generating Code...' }
if ($buildCode -ne 0) { throw "Test compilation failed ($buildCode)" }

Write-Host ''
& $exe $Filter
$code = $LASTEXITCODE

if (-not $KeepIntermediate) {
    Get-ChildItem $outDir -Filter '*.obj' | Remove-Item -Force
}

if ($code -ne 0) { throw "Tests failed ($code)" }
Write-Host 'All tests passed.' -ForegroundColor Green
