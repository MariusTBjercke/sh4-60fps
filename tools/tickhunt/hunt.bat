@echo off
rem Tick hunt: start before the game. Records until the game exits, then writes report.md.
rem docs/architecture/TICK-HUNT.md
title SH4 tick hunt
cd /d "%~dp0..\.."
python -I tools\tickhunt\record.py --report %*
echo.
echo Done. Ask Claude to read the newest session in local\hunt.
pause
