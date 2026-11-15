@echo off
rem Builds and runs test_aasound.exe (aasound.cpp on the PC against its waveOut, VS2005 x86) in obj\; exit code: the failed checks.
rem "build": only builds (the mutator runs it). COVER=1: /Od /Zi (OpenCppCoverage, then crapper).
setlocal
set OPT=/O2
if "%COVER%"=="1" set OPT=/Od /Zi
if "%VS8%"=="" set VS8=C:\Program Files (x86)\Microsoft Visual Studio 8
set VC=%VS8%\VC
set PATH=%VS8%\Common7\IDE;%VC%\bin;%PATH%
cd /d "%~dp0"
if not exist obj mkdir obj
"%VC%\bin\cl.exe" /nologo %OPT% /W3 /MT /TP test_aasound.cpp aasound.cpp /Foobj\ /Fdobj\ /Feobj\test_aasound.exe ^
  /D_CRT_SECURE_NO_WARNINGS /I"%VC%\include" /I"%VC%\PlatformSDK\Include" ^
  /link /LIBPATH:"%VC%\lib" /LIBPATH:"%VC%\PlatformSDK\Lib" winmm.lib kernel32.lib >obj\build_aasound.log || (type obj\build_aasound.log & exit /b 1)
if "%1"=="build" exit /b 0
obj\test_aasound.exe
