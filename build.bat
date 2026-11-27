@echo off
setlocal enabledelayedexpansion
REM ---------------------------------------------------------------
REM  AaronUSD_sc build script (MSVC x64 + Qt5.14.2)
REM  Toolchain vars are set by hand: vcvars64.bat calls reg.exe and
REM  fails in restricted environments.
REM  NOTE: keep this file ASCII-only. cmd reads it as GBK and a
REM        multi-byte char can swallow the line break.
REM ---------------------------------------------------------------
set "MSVC=C:\Program Files (x86)\Microsoft Visual Studio\2019\Community\VC\Tools\MSVC\14.29.30133"
set "SDK=D:\Windows Kits\10"
set "SDKVER=10.0.19041.0"
set "QTDIR=E:\MySoftWare\Qt\Qt5.14.2\5.14.2\msvc2017_64"

if not exist "%MSVC%\bin\HostX64\x64\cl.exe" goto nomsc
if not exist "%SDK%\Include\%SDKVER%\ucrt\stddef.h" goto nosdk
if not exist "%QTDIR%\bin\qmake.exe" goto noqt

set "PATH=%QTDIR%\bin;%MSVC%\bin\HostX64\x64;%SDK%\bin\%SDKVER%\x64;%PATH%"
set "INCLUDE=%MSVC%\include;%SDK%\Include\%SDKVER%\ucrt;%SDK%\Include\%SDKVER%\shared;%SDK%\Include\%SDKVER%\um;%SDK%\Include\%SDKVER%\winrt"
set "LIB=%MSVC%\lib\x64;%SDK%\Lib\%SDKVER%\ucrt\x64;%SDK%\Lib\%SDKVER%\um\x64"

set "SRC=%~dp0"

REM Build through an ASCII junction. qmake writes the build path into the
REM generated Makefile using the ANSI codepage; with a Chinese source path it
REM becomes "??" and rc.exe / moc fail with "file not found". Building via
REM C:\j_sc keeps every path in the Makefile ASCII.
if not exist "C:\j_sc\AaronUSD_sc.pro" (
    call "%~dp0mkjunction.bat"
    if errorlevel 1 goto failed
)
cd /d "C:\j_sc"

echo [1/2] qmake ...
qmake AaronUSD_sc.pro -spec win32-msvc "CONFIG+=release"
if errorlevel 1 goto failed

echo [2/2] nmake ...
nmake /NOLOGO
if errorlevel 1 goto failed

echo.
echo BUILD FINISHED  -^>  %SRC%release\AaronUSD_sc.exe
exit /b 0

:nomsc
echo [ERROR] cl.exe not found: %MSVC%
exit /b 1
:nosdk
echo [ERROR] Windows SDK not found: %SDK%
exit /b 1
:noqt
echo [ERROR] Qt not found: %QTDIR%
exit /b 1
:failed
echo [ERROR] build failed
exit /b 1
