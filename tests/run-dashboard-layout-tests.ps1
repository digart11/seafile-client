param(
    [string]$QtRoot = 'C:\Qt\6.8.3\msvc2022_64',
    [string]$VcVars = 'C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
)
$ErrorActionPreference = 'Stop'
$sourceRoot = Split-Path -Parent $PSScriptRoot
$output = Join-Path ([IO.Path]::GetTempPath()) ('seafile-layout-tests-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $output | Out-Null
$exe = Join-Path $output 'dashboard-layout-tests.exe'
$batch = Join-Path $output 'compile.cmd'
$commands = @"
@echo off
call "$VcVars" >nul
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /Zc:__cplusplus /permissive- /EHsc /MD /W4 /utf-8 /I"$QtRoot\include" /I"$QtRoot\include\QtCore" /I"$QtRoot\include\QtGui" /I"$QtRoot\include\QtWidgets" "$sourceRoot\tests\test_dashboard-layout.cpp" /Fo"$output\\" /Fe"$exe" /link /LIBPATH:"$QtRoot\lib" Qt6Core.lib Qt6Gui.lib Qt6Widgets.lib dwmapi.lib user32.lib
"@
[IO.File]::WriteAllText($batch, $commands)
& $env:ComSpec /d /c $batch
if ($LASTEXITCODE -ne 0) { throw 'Dashboard layout test compilation failed.' }
$previousPath = $env:PATH
$previousPlatform = $env:QT_QPA_PLATFORM
try {
    $env:PATH = "$QtRoot\bin;$previousPath"
    $env:QT_QPA_PLATFORM = 'offscreen'
    & $exe (Join-Path $sourceRoot 'qt-secondary.css')
    if ($LASTEXITCODE -ne 0) { throw 'Dashboard layout tests failed.' }
} finally {
    $env:PATH = $previousPath
    $env:QT_QPA_PLATFORM = $previousPlatform
}
Write-Host "Offscreen test artifacts: $output"
