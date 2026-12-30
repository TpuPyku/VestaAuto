@echo off
rem Builds the add-on "Android Auto": VestaAuto.exe (Windows CE, ARMv4) and VestaAutoPC.exe (desktop, next to
rem VestaHomePC.exe: the screen and the protocol only - GStreamer is the unit's) with Visual Studio 2005, then runs
rem test_h264au. On the unit: \ResidentFlash\VHContent\VHPlugins\VestaAuto\VestaAuto.exe (VestaHome starts it), the
rem test media from make_media.py (..\media) in \SDMemory\VestaAuto\. VestaCore: the sibling working repo when there
rem (development), else the submodule core\.
setlocal
if "%VS8%"=="" set VS8=C:\Program Files (x86)\Microsoft Visual Studio 8
set VC=%VS8%\VC
set SDK=%VS8%\SmartDevices\SDK\PocketPC2003
set PATH=%VS8%\Common7\IDE;%VC%\bin;%PATH%
set OUT=..\VestaAuto
cd /d "%~dp0"
set CORE=%~dp0..\..\VestaCore
if not exist "%CORE%\vhap.cpp" set CORE=%~dp0..\core
echo === VestaCore: %CORE%
set SRC=vestaauto.cpp gstfeed.cpp h264au.cpp aasession.cpp aasound.cpp aasplash.cpp resample.cpp aaqr.cpp ..\third_party\qrcodegen\qrcodegen.c aaproto.cpp aatls.cpp aatcp.cpp aawl.cpp aabt.cpp cpcproto.cpp "%CORE%\vhap.cpp" "%CORE%\vlogdir.cpp" "%CORE%\vlogfile.cpp" "%CORE%\vlicense.cpp" "%CORE%\vnav.cpp" "%CORE%\veq.cpp" "%CORE%\vtheme.cpp" "%CORE%\vcrash.cpp"
set OBJS=vestaauto.obj gstfeed.obj h264au.obj aasession.obj aasound.obj aasplash.obj resample.obj aaqr.obj qrcodegen.obj aaproto.obj aatls.obj aatcp.obj aawl.obj aabt.obj cpcproto.obj vhap.obj vlogdir.obj vlogfile.obj vlicense.obj vnav.obj veq.obj vtheme.obj vcrash.obj
set BR=..\third_party\bearssl-0.6
if not exist obj\arm mkdir obj\arm
if not exist obj\pc  mkdir obj\pc
if not exist "%OUT%" mkdir "%OUT%"
rem the build's date for the version (x.y.YYMMDD, VestaCore buildymd.py -> obj\buildymd.h)
python "%CORE%\buildymd.py" obj\buildymd.h
if errorlevel 1 goto fail
if not exist obj\bearssl_arm.lib call .\build_bearssl.bat || goto fail

echo === ARM (Windows CE)
"%VC%\ce\bin\x86_arm\cl.exe" /nologo /O2 /W3 /GS- /TP /c %SRC% /Foobj\arm\ /I"%CORE%" /I"%BR%\inc" /I..\third_party\compat /I..\third_party\qrcodegen ^
  /DUNICODE /D_UNICODE /DUNDER_CE=0x420 /D_WIN32_WCE=0x420 /DWINCE /DARM /D_ARM_ /DARMV4 /DNDEBUG ^
  /I"%SDK%\Include" /I"%VC%\ce\include"
if errorlevel 1 goto fail
pushd obj\arm
"%VC%\ce\bin\x86_arm\link.exe" /nologo /SUBSYSTEM:WINDOWSCE,4.20 /MACHINE:ARM /OUT:"..\..\%OUT%\VestaAuto.exe" ^
  %OBJS% ..\bearssl_arm.lib ^
  /LIBPATH:"%SDK%\Lib\armv4" /LIBPATH:"%VC%\ce\lib\armv4" coredll.lib corelibc.lib ws2.lib /NODEFAULTLIB:oldnames.lib /NODEFAULTLIB:advapi32.lib
if errorlevel 1 (popd & goto fail)
popd

echo === x86 (desktop)
"%VC%\bin\cl.exe" /nologo /O2 /W3 /MT /TP /c %SRC% /Foobj\pc\ /I"%CORE%" /I"%BR%\inc" /I..\third_party\compat /I..\third_party\compat\pc /I..\third_party\qrcodegen ^
  /DUNICODE /D_UNICODE /DWIN32 /DNDEBUG /D_CRT_SECURE_NO_WARNINGS /I"%VC%\include" /I"%VC%\PlatformSDK\Include"
if errorlevel 1 goto fail
pushd obj\pc
"%VC%\bin\link.exe" /nologo /SUBSYSTEM:WINDOWS /OUT:"..\..\%OUT%\VestaAutoPC.exe" %OBJS% ..\bearssl_pc.lib ^
  /LIBPATH:"%VC%\lib" /LIBPATH:"%VC%\PlatformSDK\Lib" user32.lib gdi32.lib kernel32.lib advapi32.lib winmm.lib ws2_32.lib
if errorlevel 1 (popd & goto fail)
popd

echo === x86 tests
call .\test_h264au.bat || goto fail
call .\test_aaproto.bat || goto fail
call .\test_aatls.bat || goto fail
call .\test_aasession.bat || goto fail
call .\test_aatcp.bat || goto fail
call .\test_aawl.bat || goto fail
call .\test_aabt.bat || goto fail
call .\test_aasound.bat || goto fail
call .\test_aaqr.bat || goto fail
call .\test_aasplash.bat || goto fail
call .\test_resample.bat || goto fail
call .\test_cpcproto.bat || goto fail
echo === OK
exit /b 0
:fail
echo === BUILD FAILED
exit /b 1
