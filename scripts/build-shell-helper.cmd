@echo off
setlocal EnableExtensions DisableDelayedExpansion
rem Run from the client source root in an x64 Visual Studio Native Tools prompt.
rem This builds the optional Explorer repair tool. It never starts the tool.
rem Source: haiwen/seafile-shell-ext, Apache 2.0. See licenses/Seafile-Shell-Extension.txt.
if not exist "..\seafile-shell-ext\shellext-fix\src\main.cpp" (
    echo Expected ..\seafile-shell-ext\shellext-fix\src next to the client. 1>&2
    exit /b 1
)
if /I not "%VSCMD_ARG_TGT_ARCH%"=="x64" (
    echo Use an x64 Visual Studio Native Tools prompt. 1>&2
    exit /b 1
)
if not exist "..\helper\" mkdir "..\helper"
if not exist "..\helper\" exit /b 1
for %%D in ("..\helper") do set "OUT=%%~fD"
set "TEMP=%OUT%"
set "TMP=%OUT%"
rem Compile from the input directory so __FILE__ contains only file names.
pushd "..\seafile-shell-ext\shellext-fix\src" || exit /b 1
for %%S in (main registry log) do (
    cl /nologo /c /O2 /GL /Gy /Oi /MD /EHsc /W3 /sdl /permissive- /utf-8 /DNDEBUG /D_CONSOLE /D_CRT_SECURE_NO_WARNINGS /DUNICODE /D_UNICODE /Fo"%OUT%\%%S.obj" %%S.cpp
    if errorlevel 1 goto failed
)
popd
pushd "%OUT%" || exit /b 1
link /nologo /MACHINE:X64 /SUBSYSTEM:CONSOLE /INCREMENTAL:NO /LTCG /OPT:REF /OPT:ICF /Brepro /MANIFEST:EMBED /MANIFESTUAC:"level='requireAdministrator' uiAccess='false'" /OUT:shellext-fix.exe main.obj registry.obj log.obj shlwapi.lib advapi32.lib
if errorlevel 1 goto failed
popd
exit /b 0

:failed
popd
exit /b 1
