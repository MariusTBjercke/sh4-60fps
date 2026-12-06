SH4-60FPS
https://github.com/MariusTBjercke/sh4-60fps

Runs Silent Hill 4: The Room at a real 60 Hz (simulation and picture),
with fixes for the things the game counts in frames. Adds a 1:1 mouse look
in first person and a mouse pan for the normal third-person camera.
The game's files are never changed: everything is patched in memory, after
checking the original bytes.

Needs:     the GOG version of Silent Hill 4: The Room (SILENT HILL 4.exe 1.0.0.1).
           Other versions are untested.

Install:   1. Close the game.
           2. Extract the zip into the game folder (the one with SILENT HILL 4.exe).
           3. Run sh4_60fps_install.bat. It keeps the current d3d8.dll as
              d3d8_upstream.dll and loads it in turn, so the GOG DirectX
              wrapper and sh4modloader (OTSMod and other plugins) keep working.
Update:    extract the new zip over the old files and run sh4_60fps_install.bat
           again. The zip contains sh4_60fps.ini: keep a copy if you changed it.
Uninstall: run sh4_60fps_uninstall.bat, then delete the sh4_60fps* files.

Settings:  sh4_60fps.ini, with a comment for every key. Each fix can be turned
           off on its own. present_fps = 30 (or enabled = 0) gives the stock game.
In game:   F7 switches between 60 Hz and the stock 30 Hz and shows the new
           rate in the top-right corner. It does nothing during a cutscene.
Mouse:     the first-person look follows the mouse 1:1 (mouse_sens_x/y).
           Hold left Alt and move the mouse to pan the third-person camera.
           F12 writes a bug report file, sh4_60fps_report_<date>_<time>.txt,
           and beeps: what the game and Henry did over the last 60 seconds,
           and the log.
Log:       sh4_60fps.log says what was applied.

Bug reports: press F12 when something looks wrong, check with F7 whether it
also happens at 30 Hz, then open an issue on GitHub
(https://github.com/MariusTBjercke/sh4-60fps/issues) with the report file,
what happened and where. A save from just before it helps most.

Known issues (60 Hz):
- The settings that are new in 0.7.0 and 0.8.0 (enemy_rolls to play_time in the ini)
  have had little testing in game. If something looks wrong, check with F7 and
  set the one that fits to 0.
- The game draws its random numbers per tick, so random events can roll
  twice as often. The ones found so far are fixed.
- Eileen's weapons and reaction to the haunting have had little testing at
  60 Hz.
- A few tick-counted effects are not adjusted yet.
- The game's videos play at their own speed at both rates. Only the fade
  at the end of a video, or when you skip one, may be slower at 60 Hz;
  not measured yet.
- Menus run at 30 Hz on purpose (several count time in ticks).
- Built for the GOG release. On another exe the mod changes nothing in
  the game (stock 30 Hz) and the log says so.
If something runs at the wrong speed, F7 shows whether it is the 60 Hz tick.

License: MIT (sh4_60fps_LICENSE.txt).
