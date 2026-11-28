param(
    [string]$QtRoot = 'C:\Qt\6.8.3\msvc2022_64',
    [string]$VcVars = 'C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat',
    [string]$Deps = (Join-Path $PSScriptRoot "..\vcpkg_installed\x64-windows")
)
$ErrorActionPreference = 'Stop'
$sourceRoot = Split-Path -Parent $PSScriptRoot
$output = Join-Path ([IO.Path]::GetTempPath()) ('seafile-status-tests-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $output | Out-Null
$exe = Join-Path $output 'connection-storage-tests.exe'
$batch = Join-Path $output 'compile.cmd'
$commands = @"
@echo off
call "$VcVars" >nul
if errorlevel 1 exit /b 1
"$QtRoot\bin\moc.exe" "$sourceRoot\src\api\api-request.h" -o "$output\moc_api_request.cpp"
if errorlevel 1 exit /b 1
"$QtRoot\bin\moc.exe" "$sourceRoot\src\api\api-client.h" -o "$output\moc_api_client.cpp"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /Zc:__cplusplus /permissive- /EHsc /MD /W4 /utf-8 /I"$QtRoot\include" /I"$QtRoot\include\QtCore" /I"$QtRoot\include\QtNetwork" /I"$QtRoot\include\QtGui" /I"$sourceRoot\src" /I"$Deps\include" "$sourceRoot\tests\test_connection-storage.cpp" "$sourceRoot\src\api\api-request.cpp" "$sourceRoot\src\api\api-error.cpp" "$output\moc_api_request.cpp" "$output\moc_api_client.cpp" /Fo"$output\\" /Fe"$exe" /link /LIBPATH:"$QtRoot\lib" /LIBPATH:"$Deps\lib" Qt6Core.lib Qt6Network.lib Qt6Gui.lib jansson.lib
"@
[IO.File]::WriteAllText($batch, $commands)
& $env:ComSpec /d /c $batch
if ($LASTEXITCODE -ne 0) { throw 'Connection/storage test compilation failed.' }
$previousPath = $env:PATH
try {
    $env:PATH = "$QtRoot\bin;$Deps\bin;$previousPath"
    & $exe
    if ($LASTEXITCODE -ne 0) { throw 'Connection/storage tests failed.' }
} finally { $env:PATH = $previousPath }
Write-Host "Focused test artifacts: $output"
