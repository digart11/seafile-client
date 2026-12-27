@echo off
setlocal
if /I not "%VSCMD_ARG_TGT_ARCH%"=="x64" exit /b 1
if not exist ..\out mkdir ..\out
cl /nologo /std:c++17 /EHsc /MT /O2 /W4 /utf-8 /DUNICODE /D_UNICODE /Fo..\out\recovery-check.obj installer\recovery-check.cpp /Fe..\out\recovery-check.exe winsqlite3.lib advapi32.lib /link /DEPENDENTLOADFLAG:0x800 /DYNAMICBASE /NXCOMPAT
