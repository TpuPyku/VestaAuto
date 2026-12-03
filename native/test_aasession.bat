@echo off
rem Builds and runs test_aasession.exe (aasession.cpp aatls.cpp aaproto.cpp aatcp.cpp + BearSSL on the PC, VS2005 x86) in obj\; exit code: the failed checks.
rem "build": only builds (the mutator runs it). COVER=1: /Od /Zi (OpenCppCoverage, then crapper).
setlocal
set OPT=/O2
if "%COVER%"=="1" set OPT=/Od /Zi
if "%VS8%"=="" set VS8=C:\Program Files (x86)\Microsoft Visual Studio 8
set VC=%VS8%\VC
set PATH=%VS8%\Common7\IDE;%VC%\bin;%PATH%
cd /d "%~dp0"
set BR=..\third_party\bearssl-0.6
if not exist obj mkdir obj
if not exist obj\bearssl_pc.lib call .\build_bearssl.bat || exit /b 1
"%VC%\bin\cl.exe" /nologo %OPT% /W3 /MT /TP test_aasession.cpp aasession.cpp aatls.cpp aaproto.cpp aatcp.cpp /Foobj\ /Fdobj\ /Feobj\test_aasession.exe ^
  /DUNICODE /D_UNICODE /D_CRT_SECURE_NO_WARNINGS /I"%BR%\inc" /I..\third_party\compat /I..\third_party\compat\pc /I"%VC%\include" /I"%VC%\PlatformSDK\Include" ^
  /link /LIBPATH:"%VC%\lib" /LIBPATH:"%VC%\PlatformSDK\Lib" obj\bearssl_pc.lib ws2_32.lib advapi32.lib kernel32.lib >obj\build_aasession.log || (type obj\build_aasession.log & exit /b 1)
if "%1"=="build" exit /b 0
obj\test_aasession.exe
