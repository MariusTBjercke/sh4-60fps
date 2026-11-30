@echo off
rem Removes sh4-60fps from the Silent Hill 4 folder this file is in and puts
rem the previous d3d8.dll back. The ini, the log and these files can be
rem deleted by hand afterwards.
setlocal
cd /d "%~dp0"

if not exist "sh4_60fps.installed" (
    echo sh4-60fps was not installed with sh4_60fps_install.bat in this folder.
    echo Nothing was changed.
    goto fail
)
tasklist /fi "imagename eq SILENT HILL 4.exe" 2>nul | find /i "SILENT HILL 4.exe" >nul
if not errorlevel 1 (
    echo Close Silent Hill 4 first.
    goto fail
)

if exist "d3d8.dll" del "d3d8.dll" || goto fail
if exist "d3d8_upstream.dll" (
    ren "d3d8_upstream.dll" "d3d8.dll" || goto fail
    echo Restored the previous d3d8.dll.
)
del "sh4_60fps.installed"
echo sh4-60fps is removed. You can delete the sh4_60fps* files now.
pause
exit /b 0

:fail
pause
exit /b 1
