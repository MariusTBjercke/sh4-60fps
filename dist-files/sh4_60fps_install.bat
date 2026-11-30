@echo off
rem Installs sh4-60fps in the Silent Hill 4 folder this file is in.
rem The d3d8.dll that is there now (GOG's DirectX wrapper or sh4modloader's
rem framework) is kept as d3d8_upstream.dll, and sh4-60fps loads it in turn.
rem Running it again after extracting a newer zip updates d3d8.dll.
setlocal
cd /d "%~dp0"

if not exist "SILENT HILL 4.exe" (
    echo This is not the Silent Hill 4 folder: SILENT HILL 4.exe is missing.
    echo Extract the zip into the folder with SILENT HILL 4.exe and run this again.
    goto fail
)
if not exist "sh4_60fps.dll" (
    echo sh4_60fps.dll is missing. Extract the whole zip into this folder.
    goto fail
)
tasklist /fi "imagename eq SILENT HILL 4.exe" 2>nul | find /i "SILENT HILL 4.exe" >nul
if not errorlevel 1 (
    echo Close Silent Hill 4 first.
    goto fail
)

if exist "sh4_60fps.installed" goto update
if exist "d3d8_upstream.dll" (
    echo d3d8_upstream.dll already exists, but this script did not create it.
    echo Nothing was changed. Restore the original d3d8.dll first.
    goto fail
)
if exist "d3d8.dll" (
    ren "d3d8.dll" "d3d8_upstream.dll" || goto fail
    echo Kept the previous d3d8.dll as d3d8_upstream.dll.
)
echo installed by sh4_60fps_install.bat> "sh4_60fps.installed"

:update
copy /y "sh4_60fps.dll" "d3d8.dll" >nul || goto fail
echo sh4-60fps is installed. Start the game as usual.
echo Settings: sh4_60fps.ini   Log: sh4_60fps.log
pause
exit /b 0

:fail
pause
exit /b 1
