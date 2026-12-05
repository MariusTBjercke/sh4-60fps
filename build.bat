@echo off
rem Build sh4_60fps.dll (32-bit proxy) or the throwaway plugin ABI probe.
rem
rem   cmd /c build.bat          -> build\sh4_60fps.dll
rem   cmd /c build.bat probe    -> build\sh4_60fps_probe.dll (docs/re/OPEN-QUESTIONS.md Q13)
rem
rem The MSVC x86 toolchain path comes from config.local.toml ([build].vcvars),
rem which is git-ignored; config.example.toml shows the shape. Always x86: the
rem game is 32-bit.
setlocal
pushd "%~dp0" || exit /b 1

set "TARGET=%~1"
if "%TARGET%"=="" set "TARGET=proxy"

set "VCVARS="
for /f "usebackq tokens=2 delims='" %%a in (`findstr /r /c:"^vcvars" "config.local.toml"`) do set "VCVARS=%%a"
if not defined VCVARS (
    echo build: no [build].vcvars in config.local.toml - copy config.example.toml and set it
    goto :fail
)
if not exist "%VCVARS%" (
    echo build: vcvars not found: %VCVARS%
    goto :fail
)

call "%VCVARS%" >nul
if errorlevel 1 (
    echo build: vcvars32.bat failed
    goto :fail
)

if not exist build mkdir build

if /i "%TARGET%"=="probe" goto :probe
if /i not "%TARGET%"=="proxy" (
    echo build: unknown target "%TARGET%" ^(use proxy or probe^)
    goto :fail
)

:proxy
rem sites.h is generated from data/sites.json; there is no hand-copied byte in src\.
python tools\gen-sites.py
if errorlevel 1 goto :fail

rc /nologo /fo build\version.res src\version.rc
if errorlevel 1 goto :fail

cl /nologo /LD /O2 /GS /W4 /MT /Fo:build\ /Fd:build\sh4_60fps.pdb ^
   /Fe:build\sh4_60fps.dll ^
   src\enginefix.c src\log.c src\ini.c src\patch.c src\hash.c src\chain.c src\proxy.c ^
   src\paths.c src\clock.c src\telemetry.c src\interp.c src\census.c src\replay.c ^
   src\ticktoggle.c src\watch.c src\dlgprobe.c src\report.c src\quicksave.c src\osd.c src\crashlog.c src\sitehits.c ^
   /link /DEF:src\d3d8.def /MACHINE:X86 /Brepro build\version.res bcrypt.lib user32.lib
if errorlevel 1 goto :fail
echo build: build\sh4_60fps.dll
goto :done

:probe
rem /MD on purpose: the plugin ABI passes std::vector<std::string> by value,
rem so a probe must use the same dynamic MSVCP140 ABI as the framework.
cl /nologo /LD /O2 /GS /W4 /MD /EHsc /Fo:build\ /Fd:build\probe.pdb ^
   /Fe:build\sh4_60fps_probe.dll ^
   src\probe\plugin_probe.cpp ^
   /link /DEF:src\probe\plugin_probe.def /MACHINE:X86 /Brepro
if errorlevel 1 goto :fail
echo build: build\sh4_60fps_probe.dll
goto :done

:fail
popd
exit /b 1

:done
popd
exit /b 0
