# sh4-60fps

Runs **Silent Hill 4: The Room** at a real 60 Hz: the simulation and the picture, not just a
repeated frame. It also fixes the things the game counts in frames, so they keep their original
speed. In first person the mouse look is 1:1, and the normal third-person camera can be panned with
the mouse.

One `d3d8.dll`. Every change is made in memory after checking the original bytes. No game file is
changed.

## Install

Needs the **GOG version** (`SILENT HILL 4.exe`, file version 1.0.0.1). Other versions are untested.
On another exe the mod changes nothing in the game: the game runs as stock 30 Hz and the log says so.

1. Close the game.
2. Extract the zip from the [releases](https://github.com/MariusTBjercke/sh4-60fps/releases) into
   the game folder (the one with `SILENT HILL 4.exe`).
3. Run `sh4_60fps_install.bat`.

The installer keeps the current `d3d8.dll` as `d3d8_upstream.dll` and the mod loads it in turn. GOG's
DirectX wrapper and [sh4modloader](https://github.com/zealottormunds/sh4modloader) with its plugins
(OTSMod and others) keep working.

**Update:** extract the new zip over the old files and run `sh4_60fps_install.bat` again. The zip
contains `sh4_60fps.ini`, so keep a copy first if you changed it.
**Uninstall:** run `sh4_60fps_uninstall.bat`, then delete the `sh4_60fps*` files.

## Use

- **F7** switches between 60 Hz and the stock 30 Hz in game and shows the new rate in the top-right
  corner for two seconds. During a cutscene it does nothing (and says so): press it again afterwards.
- **Mouse:** in first person the view follows the mouse 1:1. In third person, hold **left Alt** and
  move the mouse to pan the camera, as the right stick does on a gamepad.
- Menus run at 30 Hz on purpose: several of them count time in frames.
- **F12** writes a bug report file, `sh4_60fps_report_<date>_<time>.txt`, next to the game and
  beeps. It holds what the game and Henry were doing over the last 60 seconds and the log.
- `sh4_60fps.log` next to the game lists what was applied.

## Reporting a problem

When something looks or feels wrong at 60 Hz:

1. Press **F12** right away, while it is happening or just after.
2. Press **F7** and see whether it also happens at 30 Hz. If it does, it is most likely the game.
3. Open an [issue](https://github.com/MariusTBjercke/sh4-60fps/issues) that says what happened and
   where, and attach the report file. A save from just before it helps most: with it the problem
   can be replayed and traced.

## Settings

`sh4_60fps.ini` in the game folder has a comment for every key. The shipped file turns the 60 Hz
set on. A missing key is off, so each fix can be turned off on its own.

| Section | What |
|---|---|
| `[core]` | `enabled = 0` loads and logs only; `log` sets the detail |
| `[time]` | `present_fps`, `fps_global`, `anim_fps`, `experimental`: 60 for the 60 Hz simulation, `present_fps = 30` for the stock game |
| `[fixes]` | `window_look`: the crash on the second look out of the apartment window; `candle`: the crash when a Holy Candle is set down; `load_memory`: the original game's memory leak on every loaded save |
| `[tick]` | one key per tick-counted thing kept at its stock speed: fades, effects, footsteps, head bob, dialogue pauses, HUD blinks, turning, walking with the weapon ready, action animations, title menu, the street outside, the window knock, the peephole, look speed, cutscenes, the dogs' movement and attacks, the ghosts' and the wall enemies' decisions, the slugs, swaying creatures, the giant head's eyes, Eileen, other enemies' decisions, the hauntings in room 302, moving objects, animation blends, gamepad vibration, candle flames, the radio's subtitles, `menus` at 30 Hz |
| `[osd]` | `rate`: the on-screen message after F7 |
| `[input]` | `mouse_look`, `mouse_sens_x/y`, `pan_key`, `pan_invert_x/y`, `pan_range_x/y`, `pan_level` |
| `[keys]` | `rate_toggle` (F7), `report` (F12); F1..F24 or a virtual-key code, 0 = off |
| `[dev]` | `skip_intro`: skip the logo screens and the intro movie |

The developer sections (`[debug]`, `[interp]`, `[telemetry]`, more `[keys]`) are listed in
[docs/architecture/DLL.md](docs/architecture/DLL.md).

## Known issues

- The `[tick]` keys that are new in 0.7.0 and 0.8.0 (`enemy_rolls` to `play_time` in the ini) come from
  reading the game's code and have had little testing in game. If something looks wrong, check it with
  F7, and set the key that fits to 0.
- The game draws random numbers per tick, so at 60 Hz random events can roll twice as often. The rolls
  found so far are fixed; a few places are left out
  ([docs/re/TICK-IDIOMS.md](docs/re/TICK-IDIOMS.md)).
- How Eileen is affected by the haunting, and her weapons, have had little testing at 60 Hz.
- A few tick-counted effects are not adjusted yet ([docs/re/TICK-RATE.md](docs/re/TICK-RATE.md) §5.1).
- The game's videos play at their own speed at both rates. Only the fade at the end of a video, or when you skip one, may be
  slower at 60 Hz; that has not been measured yet.
- A gamepad should behave as in the stock game. It has had less testing than mouse and keyboard.

## Why this is not a one-byte patch

The 30 fps limit is not a cap someone added: it is the engine's tick rate. The main loop computes a
frame period of `QueryPerformanceFrequency / 30` and runs one update and one render per period. The
"delta time" the game logic reads is a constant `1/30` set at start-up. Some systems scale by that
constant, some hard-code `1/30`, and many simply count frames. Raising the clock moves all three
at once, so each frame-counted system needs its own fix.
[docs/re/TIME-BASE.md](docs/re/TIME-BASE.md) and [docs/re/TICK-RATE.md](docs/re/TICK-RATE.md) have
the details, with addresses.

## For developers

| Path | What |
|---|---|
| `data/sites.json` | Every patch site: RVA, original and patched bytes, masked signature, ini knob |
| `src/` | The proxy DLL: chain, ini, log, verify-before-write patch engine, tick switch, input |
| `tools/verify-sites.py` | Checks the table against an exe, by RVA or by signature (read-only) |
| `tools/install.ps1` / `uninstall.ps1` | Development install with a manifest and a module-stack check |
| `tools/package-release.ps1` | Builds the release zip |
| `docs/re/` | Time base, address map, prior art, open questions |
| `docs/architecture/` | DLL design, interpolation research, telemetry schema |
| `docs/testing/`, `docs/validation/` | The in-game test protocol and what each run observed |

Requirements: Visual Studio with the x86 C++ tools (`vcvars32.bat`), Python 3.11+ for the tools
(no third-party packages), and Ghidra only to re-derive addresses.

```powershell
Copy-Item config.example.toml config.local.toml   # set the game folder and vcvars32.bat
python tools\verify-sites.py                     # every site ok on your exe
cmd /c build.bat                                 # -> build\sh4_60fps.dll (32-bit)
powershell -ExecutionPolicy Bypass -File tools\install.ps1   # game closed
```

`AGENTS.md` is the project's working notes for people and coding agents. It covers the verified
facts, the rules and the reading order.

## License

MIT, see [LICENSE](LICENSE).
