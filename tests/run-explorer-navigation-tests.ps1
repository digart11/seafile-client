param(
    [string]$QtRoot = 'C:\Qt\6.8.3\msvc2022_64',
    [string]$VcVars = 'C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat',
    [switch]$Preview
)
$ErrorActionPreference = 'Stop'
$sourceRoot = Split-Path -Parent $PSScriptRoot
$scriptSource = Join-Path $PSScriptRoot 'test_explorer-navigation.cpp'
$moduleSource = Join-Path $sourceRoot 'src\utils\explorer-navigation.cpp'
$pathSource = Join-Path $sourceRoot 'src\sync-paths.cpp'
$sourceInclude = Join-Path $sourceRoot 'src'
$icon = Join-Path $sourceRoot 'seafile.ico'
$output = Join-Path ([IO.Path]::GetTempPath()) ('seafile-explorer-tests-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $output | Out-Null
$exe = Join-Path $output 'explorer-navigation-tests.exe'
$batch = Join-Path $output 'compile.cmd'
$commands = @"
@echo off
call "$VcVars" >nul
if errorlevel 1 exit /b 1
cd /d "$output"
cl /nologo /std:c++17 /Zc:__cplusplus /permissive- /EHsc /MD /W4 /utf-8 /I"$QtRoot\include" /I"$QtRoot\include\QtCore" /I"$sourceInclude" "$scriptSource" "$moduleSource" "$pathSource" /Fe"$exe" /link /LIBPATH:"$QtRoot\lib" Qt6Core.lib shell32.lib shlwapi.lib advapi32.lib ole32.lib
"@
[IO.File]::WriteAllText($batch, $commands)
& $env:ComSpec /d /c $batch
if ($LASTEXITCODE -ne 0) { throw 'Explorer test compilation failed.' }
$previousPath = $env:PATH
$previousLogging = $env:QT_FORCE_STDERR_LOGGING
try {
    $env:PATH = "$QtRoot\bin;$previousPath"
    $env:QT_FORCE_STDERR_LOGGING = '1'
    $testArgs = @($icon)
    if ($Preview) { $testArgs += '--preview' }
    Write-Host "Test executable: $exe"
    & $exe @testArgs
    if ($LASTEXITCODE -ne 0) { throw 'Explorer navigation or sync path tests failed.' }
} finally {
    $env:PATH = $previousPath
    $env:QT_FORCE_STDERR_LOGGING = $previousLogging
}
