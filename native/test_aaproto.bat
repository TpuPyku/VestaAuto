@echo off
rem Builds and runs test_aaproto.exe (aaproto.cpp on the PC, VS2005 x86) in obj\; exit code: the failed checks.
rem "build": only builds (the mutator runs it). COVER=1: /Od /Zi (OpenCppCoverage, then crapper).
setlocal
set OPT=/O2
if "%COVER%"=="1" set OPT=/Od /Zi
if "%VS8%"=="" set VS8=C:\Program Files (x86)\Microsoft Visual Studio 8
set VC=%VS8%\VC
set PATH=%VS8%\Common7\IDE;%VC%\bin;%PATH%
cd /d "%~dp0"
if not exist obj mkdir obj
"%VC%\bin\cl.exe" /nologo %OPT% /W3 /MT /TP test_aaproto.cpp aaproto.cpp /Foobj\ /Fdobj\ /Feobj\test_aaproto.exe ^
  /D_CRT_SECURE_NO_WARNINGS /I"%VC%\include" /link /LIBPATH:"%VC%\lib" >obj\build_h264au.log || (type obj\build_h264au.log & exit /b 1)
if "%1"=="build" exit /b 0
obj\test_aaproto.exe
