@echo off
REM Create an ASCII-only junction C:\j_sc -> this project dir.
REM qmake writes the build path into Makefile as ANSI; a Chinese path ends up
REM as "??" there and rc.exe/moc fail with "file not found". Building through
REM the junction keeps every generated path ASCII while sources stay put.
if exist C:\j_sc rmdir C:\j_sc
mklink /J C:\j_sc "%~dp0."
if errorlevel 1 goto failed
echo OK: C:\j_sc -^> %~dp0
exit /b 0
:failed
echo FAILED
exit /b 1
