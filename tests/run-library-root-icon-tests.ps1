param(
    [string]$QtRoot = 'C:\Qt\6.8.3\msvc2022_64',
    [string]$VcVars = 'C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
)
$ErrorActionPreference = 'Stop'
$sourceRoot = Split-Path -Parent $PSScriptRoot
$testSource = Join-Path $PSScriptRoot 'test_library-root-icon.cpp'
$icon = Join-Path $sourceRoot 'images\sea.ico'
# Build and run ONLY the standalone test, entirely outside the checkout.
$output = Join-Path ([IO.Path]::GetTempPath()) ('seafile-icon-tests-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $output | Out-Null
$exe = Join-Path $output 'library-root-icon-tests.exe'
$obj = Join-Path $output 'library-root-icon-tests.obj'
$batch = Join-Path $output 'compile.cmd'
$commands = @"
@echo off
call "$VcVars" >nul
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /Zc:__cplusplus /permissive- /EHsc /MD /W4 /utf-8 /I"$QtRoot\include" /I"$QtRoot\include\QtCore" "$testSource" /Fo"$obj" /Fe"$exe" /link /LIBPATH:"$QtRoot\lib" Qt6Core.lib shell32.lib user32.lib ole32.lib
"@
[IO.File]::WriteAllText($batch, $commands)
& $env:ComSpec /d /c $batch
if ($LASTEXITCODE -ne 0) { throw 'Standalone test compilation failed.' }
$previousPath = $env:PATH
try {
    $env:PATH = "$QtRoot\bin;$previousPath"
    & $exe $icon
    if ($LASTEXITCODE -ne 0) { throw 'Library root icon tests failed.' }
} finally {
    $env:PATH = $previousPath
}
Write-Host "Standalone test artifacts: $output"
