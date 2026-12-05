# DLL design

The deliverable is a 32-bit DLL loaded into `SILENT HILL 4.exe` that patches memory, never the file.
This document is the contract for item `02`; it is written before the code so the skeleton starts
from the constraints rather than discovering them.

## Injection

The game already loads `d3d8.dll` from its own folder (GOG ships a wrapper there) and imports
`Direct3DCreate8` from it. The cleanest vector is a **proxy `d3d8.dll`**:

1. `d3d8.dll` becomes our module.
2. It `LoadLibrary`s the original wrapper, which must be renamed (the installer uses
   `d3d8_upstream.dll`), and forwards every export to it — in practice `Direct3DCreate8` plus the
   validation helpers.
3. The device and scene calls still reach the GOG wrapper, so its features keep working.

Alternative: `dinput8.dll`, which the game also loads from its folder. `d3d8.dll` is preferred
because the presentation layer will need the device anyway. Do not require ASI loaders; the fewer
moving parts between the game and the driver, the easier the A/B test.

`plugins\OTSMod.dll` (sh4modloader) must keep working. Loading a second proxy in its place would
break it; chaining avoids that.

## Load modes and dependencies

The mod must work on a clean GOG install, and it must coexist with sh4modloader. Those are two
different loaders. The answer is **one core with two thin entry layers**, not one binary that
guesses what it is, and not a plugin-only release.

| Mode | How it loads | Depends on | Ships as |
|---|---|---|---|
| **Proxy (default)** | the game resolves `d3d8.dll` from its folder | the game, nothing else | `d3d8.dll` + an installer that renames the previous occupant |
| **Plugin (optional)** | SH4Framework loads it from `plugins\` and calls `LoadPlugin`/`Update` | sh4modloader | `plugins\sh4_60fps.dll` |

Why not one binary for both: the plugin ABI passes `std::vector<std::string>` **by value**
(`?ExecuteCommand@@YGHV?$vector@…`), so a plugin must use the same dynamic `MSVCP140` ABI as the
framework, while a proxy on a clean machine should not require the VC redist at all (static CRT).
Two thin builds around a shared C core is the honest layout. The core never includes the other
layer's entry code.

The proxy never *requires* the framework, the GOG wrapper, or sh4modloader. It resolves whatever is
below it and forwards; if nothing is there it falls back to the system `d3d8.dll`. A machine with
the framework installed gets the same behaviour, just one link longer.

The plugin mode is not a dependency either: it is a second artifact for people who already run
sh4modloader, and the faster path to a per-frame entry point during development.

## Upstream resolution (proxy mode)

Load by **full path**, never by bare name — a bare `LoadLibrary("d3d8.dll")` resolves to ourselves.

1. `d3d8_upstream.dll` — what the installer renamed the previous occupant to.
2. `d3d8_framework.dll` — installs that used that convention.
3. `ori_d3d8.dll` — GOG's wrapper, when it is present and no framework is above it.
4. The system `d3d8.dll` (`%SystemRoot%\SysWOW64\d3d8.dll`) — last resort; the GOG wrapper's display
   options are lost, so log it loudly.

First hit wins and is logged with its hash. No hit: log `no upstream` and return null from
`Direct3DCreate8` rather than crash.

**Implementation note.** `DllMain` only *selects and hashes* the winner; the `LoadLibraryW` happens
on the first exported call. Loading a DLL from `DllMain` runs the upstream's `DllMain` under the
loader lock, and the framework itself loads `ori_d3d8.dll` and the plugins, so the proxy must not do
that. The forwarders share one `INIT_ONCE`, so the load is still one-shot and thread-safe.

## Install order

sh4modloader first, then this mod. The framework's installer renames whatever is in the `d3d8.dll`
slot to `ori_d3d8.dll`; running it after us shuffles the chain into a confusing (if usually still
working) layout. `tools/install.ps1` detects and refuses an unknown occupant instead of guessing.

## Load order (matters)

1. `DllMain(DLL_PROCESS_ATTACH)`: select and hash the original module, read the ini, open the log.
2. Verify every site in the embedded table (generated from `data/sites.json`): bytes at RVA must
   match `original`. Record `ok`/`verify-failed` per site — including disabled ones, so the log
   always says whether the table still fits the exe.
3. `VirtualProtect` the page to `PAGE_EXECUTE_READWRITE`, write `patched`, restore protection.
4. Install hooks (only for features that are on).
5. Log one line per action and one summary line.

`0x5D5248` is written during graphics init (`0x403169`), so the fps knob must patch the immediate
there, or write the global after init from a frame hook. Patching the immediate is deterministic;
prefer it.

## Patch engine

The table is generated from `data/sites.json` at build time (`tools\gen-sites.py` → `src/sites.h`),
so there is exactly one source of truth.

```c
typedef struct {
    const char* id;
    uint32_t    rva;        // VA = 0x400000 + rva
    uint8_t     original[8];
    uint8_t     patched[8];
    uint8_t     width;
    uint8_t     section;    // .text / .rdata, for the protection call
    uint8_t     enabled;    // from the ini
} Sh4Site;
```

Rules:

* Supported build first (since 1.0.0). At attach the DLL hashes the running exe
  (`GetModuleFileNameW(NULL)`, whatever its file name). If size or sha256 differ from the build
  `data/sites.json` was proven on (`SH4_EXE_SIZE`/`SH4_EXE_SHA256` in the generated header), the ini is
  ignored, the code defaults apply with F7 off, no site is read or written, and the log says
  `build: not the supported game ...` and `sites: not checked (unsupported build); patches: 0 applied`.
  The stubs return into the exe at fixed addresses and some copy the instructions they replace, so a
  per-site byte check alone could pass a partial patch on another build, which is worse than the
  stock 30 Hz. The `[core] log` level is kept. Nothing else in the DLL may touch game memory at attach
  unless its key is on (the `[interp]` prototype resets its flag only when it runs).
* Verify before write. On mismatch: skip that site, log `verify-failed <id>`, continue. A partial
  patch is better than a corrupted process, and the log says which one is missing.
* Verify disabled sites too, without writing them: the line ends in `(disabled)`. That is how the
  skeleton proves the table still matches the exe while nothing is patched.
* Write the smallest range: one byte for the scheduler, four for the constants.
* Log both the VA and the original/patched bytes so a later session can diff against the docs.
* Never patch in `DllMain` while another thread could be inside the patched function. The sites here
  are start-up data or a constant read later; still, do the work before the game's init runs, which
  `DllMain` satisfies.
* Two summary lines always close the pass: `sites: n/n verified, m disabled` and
  `patches: n applied, m disabled` (failure counts are appended only when non-zero).

## Configuration

`sh4_60fps.ini` next to the DLL. In the code every key is off by default (a missing key is off).
The shipped `dist-files/sh4_60fps.ini` turns on the 60 Hz set: `[core] enabled`, the four
`[time]` keys, `[fixes]`, every `[tick]` key, `mouse_look`, `pan_key = 0xA4` and `pan_level`.
It leaves out the developer sections below (`[debug]`, `[interp]`, `[telemetry]`). The defaults
in code are:

```ini
[core]
enabled        = 0   ; master switch, off means "load and log only"
log            = 0   ; 0 = summary, 1 = per-site, 2 = per-frame

[time]
present_fps    = 30  ; 30 = stock, 60 = scheduler at 60 Hz
fps_global     = 30  ; 30 = stock dt; 60 = dt = 1/60, without touching 1/30
legacy_130     = 0   ; 1 = legacy: also patch the 1/30 constants (old M1 experiment)
anim_fps       = 30  ; 30 = stock clip timebase; 60 = patch the two 30.0f pushes
experimental   = 0   ; 1 = allow tick-rate > 30 (strategy A / item 07)
match_dt       = 0   ; legacy alias: 1 = fps_global 60 + legacy_130 1

[fixes]
window_look    = 0   ; 1 = window-view crash fix at 0x54FCB1, safe at 30 and 60
candle         = 0   ; 1 = Holy Candle crash fix: CALL 0x417F50 at 0x540245 (place-candle action 0x540110) goes to a DLL wrapper that reports no clip frame once the hand candle 0x010A40B0 is gone, so the frame-28 match places it once; safe at 30 and 60
load_memory    = 0   ; 1 = stock leak: the two CALL 0x552000 in the end of a game 0x414A00 (at 0x414A1D and 0x414A36) go to a DLL wrapper that hands out the model pools retired one call earlier instead of allocating new ones (333 KB per quit and load); independent of the tick rate

[tick]
fade           = 0   ; 1 = halve the loop fade step at 60 Hz (0x41514A)
gates          = 0   ; 1 = double the particle/hit frame masks at 60 Hz
step_ramp      = 0   ; 1 = halve the per-tick decrement of the third-person footstep slow-down (0x52EA11) at 60 Hz
fp_bob         = 0   ; 1 = halve the first-person head-bob/footstep phase step (0x4FFCDB) at 60 Hz
dialogue       = 0   ; 1 = actor dialogue block wait (0x44C4D4, wait * 30 / 30 ticks) follows the tick rate; left stock when eileen = 1, which counts the same lines at 30 a second
eye            = 0   ; 1 = first-person HUD icon pulse step (0x4F4D4F) -> DLL constant pi/12 * 30 / rate (the eye, owner-verified)
hp_bar         = 0   ; 1 = HP bar blink (0x50E0F0): three sine steps and counter wraps scaled to the tick rate
turn           = 0   ; 1 = player turn step per tick (movers 0x52D710, 0x534590, 0x534620) scaled to the tick rate
title          = 0   ; 1 = title menu pulse (0x5289AA) and fade-in steps (0x52A80F, 0x52A841) scaled to the tick rate
mouse          = 0   ; 1 = mouse counts per tick x 1/24 (0x5BD6D4, nine operands; -1/24 in the 1.0.0.1 cave 0x5B62A9) x rate/30, first-person look steps 1/15 and 0.1 x 30/rate
peephole       = 0   ; 1 = peephole look gain 0.015/0.0075 and decay 0.9 per tick (0x508930, 0x508BC0) scaled to the tick rate
anim_step      = 0   ; 1 = clip steps in stock 30 Hz units: the four timebase reads (0x418D55, 0x4180AB, 0x4180D4, 0x4190EC) read a DLL 256, and the steppers (CALL 0x418E80 at 0x4192A6; the three CALL 0x4184D0; the two step-derived CALL 0x418480) net step x 30/rate, remainder spread by the frame counter (docs/validation/10-anim-step-2026-12-01.md)
scene_speed    = 0   ; 1 = the cutscene motion player steps 30 / the current rate frames per tick: the operand of FLD [0x012E7C50] at 0x560A6E points at a DLL float that follows every rate switch (0x5600B0 set it once, so a scene set up at 30 Hz ran 2x at 60, and F7 inside a scene broke it) (docs/validation/10-scene-speed-2026-12-01.md)
dog_motion     = 0   ; 1 = the dog mover 0x48CF30 adds its per-clip table move x 30 / the current rate per tick: the operand of FDIVR [0x5B729C] (1.0) at 0x48CFC2 and 0x48D21E points at the scene_speed float (docs/validation/11-dog-motion-2026-12-02.md)
dog_attack     = 0   ; 1 = the dogs' per-tick dice rolls keep their chance per second: the IDIV divisors MOV ECX,30 at 0x48FE31 (state 19 attack) and 10/15/45 at 0x48DE3A/0x48DEA3/0x48DEE0 (evade check 0x48DD40) are doubled at 60 Hz and switched back on F7
flame          = 0   ; 1 = the Holy Candle flame and glow frames (CALL 0x545A50 at 0x53FCEB in the placed-candle draw 0x53FAC0) and the scene flames 0x013D6E60 (CALL 0x5461D0 at 0x508399, and every caller of 0x5461D0 through an entry JMP at 0x5461D0, e.g. candle entities) step on ticks where frame x 30 / rate changes; DLL wrappers that read the rate, so no F7 switching is needed
wall_attack    = 0   ; 1 = the wall enemies' three per-tick rolls while hidden (update 0x49D0C0, state 2 0x49D270; CALL 0x4215D0 at 0x49D305, 0x49D3E0, 0x49D3FF; rand < 0.01/0.1/0.003) go to the ghosts' wrapper, which scales the random value by rate/30; reads the rate, no F7 switching
spring         = 0   ; 1 = the sway spring 0x4216D0 (25 callers) starts with a JMP to a stub that, above 30 Hz, sets damp^(30/rate), the stiffness with the same eigenvalues per second and the kick x (30/rate)^1.5; the peephole creatures (0x4AC930) decay x 0.95^(30/rate) and follow 1 - 0.8^(30/rate); reads the rate, no F7 switching
slug           = 0   ; 1 = the slugs (update 0x48BD30): crawl pause roll CALL 0x4215D0 at 0x489A6E to the ghosts' wrapper; tail factor ramp 0.05 at 0x4898DB/0x4898F8 -> 0.05 x 30/rate; body chain CALL 0x48A080 at 0x48BD66 with the follow factor (f x m)^(30/rate); turn CALL 0x421B30 at 0x48980D with the angle x 30/rate; reads the rate, no F7 switching
giant_head     = 0   ; 1 = the eyes of the giant head in the hospital (update 0x4E2EB0, JMP at its entry) get a new random shake 30 times a second; reads the rate, no F7 switching
enemy_rolls    = 0   ; 1 = 30 more per-tick rolls of enemies, the stutter 0x4BA438 and the contact hit 0x4CC9A2 (CALL 0x4215D0, docs/re/TICK-IDIOMS.md section 2) keep their chance per second: 27 go to the ghosts' wrapper (one is Walter's stop on his walk, 0x4A250B, docs/validation/12-final-fight-2026-12-05.md), two rest timers to one that returns rand x 30/rate, the ghosts' idle roll at 0x4B0013 (tested at both ends) to one that rolls on 30 ticks a second and returns 0.5 on the others; reads the rate, no F7 switching; not tested in game (docs/validation/11-enemy-rolls-2026-12-04.md)
crawler        = 0   ; 1 = the crawling enemy 0x476170: pause roll CALL 0x4215D0 at 0x47564D to the ghosts' wrapper; follow factor ramp 0.05 at 0x47581D/0x47583A/0x475B18/0x475B35 -> 0.05 x 30/rate; turn CALL 0x421B30 at 0x475766/0x475A5E with the angle x 30/rate (needs spring = 1); body chain CALL 0x475BC0 at 0x476198 with the follow factor f^(30/rate); reads the rate, no F7 switching; not tested in game (same file)
haunting       = 0   ; 1 = the hauntings in room 302 age on 30 ticks a second (CALL 0x547CB0 at 0x548249 to a stub) and the time away that may start a new one is counted in 30 Hz ticks (CALL 0x4F75C0 at 0x547D93 to a wrapper); the rattling windows (update 0x54AC50, JMP at its entry) step 30 times a second, and so do the counters of the picture, sofa, telephone, dolls, television, clock and flesh; the figure's clips play through; reads the rate, no F7 switching; not tested in game (docs/validation/11-haunting-2026-12-04.md)
street_spawn   = 0   ; 1 = the spawners of the street cars and pedestrians outside the window (0x54E1A0, 0x550B10; pushes at 0x54BA5B, 0x54BA7F) run 30 times a second; reads the rate, no F7 switching; not tested in game (docs/validation/11-coverage-2026-12-04.md)
wanderer       = 0   ; 1 = the wandering character 0x4E0680 (world 3 scene 20) waits, turns and walks on 30 ticks a second (CALL [EDI] at 0x4E06A6); reads the rate, no F7 switching; not tested in game (docs/validation/11-coverage-2026-12-04.md)
objects        = 0   ; 1 = scenery objects that count ticks move at their 30 Hz speed (the water prison wheels 0x4EAC70 and 0x4EAFC0, 0x4DD550, 0x4D56A0, 0x4EA710, 0x4DBC90, 0x4E58B0, 0x4E7270, 0x4E28E0, 0x4E3D20, 0x54F770); reads the rate, no F7 switching; not tested in game (docs/validation/11-coverage-2026-12-04.md)
effects        = 0   ; 1 = camera shake signs (0x4DFB7C, 0x4E355A, 0x4E3997), the event fade 0x4E7B30, the closing interaction eye (0x4F4D16), the overlay 0x443310 and how far the torch's flame trails (0x469960); reads the rate, no F7 switching; not tested in game (docs/validation/11-coverage-2026-12-04.md)
crossfade      = 0   ; 1 = blends between two animation clips last as long as at 30 Hz (FMUL at 0x419525 reads the tick rate), for every character; reads the rate, no F7 switching; not tested in game (docs/validation/11-coverage-2026-12-04.md)
rumble         = 0   ; 1 = gamepad vibration is stepped 30 times a second (CALL 0x4F81B0 at 0x42D084, 0x4F92B9); reads the rate, no F7 switching; not tested in game (docs/validation/11-coverage-2026-12-04.md)
approach       = 0   ; 1 = Henry is eased to a fixed place (0x5424F0) and the automatic turn to an interaction ramps up (0x5010E0) as at 30 Hz; reads the rate, no F7 switching; not tested in game (docs/validation/11-coverage-2026-12-04.md)
eileen_pose    = 0   ; 1 = Eileen's head turn (0x43D950) and foot placement (0x43D120, 0x43D290, 0x43D3E0) as at 30 Hz; reads the rate, no F7 switching; not tested in game (docs/validation/11-coverage-2026-12-04.md)
walkers        = 0   ; 1 = the world 2 follower 0x4ED000 and Eileen in the last fight 0x44B110 decide on 30 ticks a second and walk with the speed x 30/rate on every tick (CALL at 0x4ED0A8, 0x4ED144, 0x44B1B8, 0x44B373); reads the rate, no F7 switching; not tested in game (docs/validation/12-second-round-2026-12-05.md)
grab           = 0   ; 1 = the grab timer uses 1/30 instead of 1/fps for the movement of the stick (CALL at 0x53C716); the same at both rates; not tested in game (docs/validation/12-second-round-2026-12-05.md)
medallion      = 0   ; 1 = the floor of 0.01 damage per tick in 0x53A8D0 is 0.01 x 30/rate (0x53ABAB, 0x53ABF4); switched by F7; not tested in game (docs/validation/12-second-round-2026-12-05.md)
dogs           = 0   ; 1 = dog turn 0x48D560 (JMP at its entry, angle x 30/rate), weave 0x48D3E0, stuck test 0x48DA6D, head turn 0x48C9D0, footsteps 0x48C2DA; reads the rate, no F7 switching; not tested in game (docs/validation/12-second-round-2026-12-05.md)
look_at        = 0   ; 1 = the first-person turn to an object (0x4FFDA0) and the pitch back to level (0x52DD5D) take 1 - 0.9^(30/rate) per tick; reads the rate, no F7 switching; not tested in game (docs/validation/12-second-round-2026-12-05.md)
camera         = 0   ; 1 = the third-person camera's vertical speed uses 1/30 instead of 1/fps as its gain (CALL at 0x4FE7D8); the same at both rates; not tested in game (docs/validation/12-second-round-2026-12-05.md)
henry          = 0   ; 1 = idle animation after 540 x rate/30 ticks (0x5385E7), breathlessness 0.998^(30/rate) (0x538596), head turn 0x534150; switched by F7; not tested in game (docs/validation/12-second-round-2026-12-05.md)
play_time      = 0   ; 1 = the play time in the save list and on the result screen is divided by the F7 rate, not the menu's (CALL 0x55AE50 at 0x4F7609, 0x4F75DD); not tested in game (docs/validation/12-second-round-2026-12-05.md)
eileen         = 0   ; 1 = Eileen (update 0x44ADE0, JMP at its entry): her decisions, waits, timers, regeneration and condition run on 30 ticks a second; the ticks between only walk (CALL 0x441AE0 at 0x44AF92 with the speed x 30/rate), animate and draw her; haunting (0x43FAB0 after 0x43FBBF) uses the real frame time on every tick; reads the rate, no F7 switching
ghost_attack   = 0   ; 1 = the world 2 ghosts' six per-tick rolls (CALL 0x4215D0 at 0x4AD983, 0x4AE744, 0x4B02A4, 0x4B08CF, 0x4B0AEF, 0x4B252A; rand < 0.01/0.001/0.005) go to a DLL wrapper that scales the random value by rate/30, so the chance per second is the stock one; reads the rate, no F7 switching
voice_sync     = 0   ; 1 = the voice play position the subtitle sync 0x4D9D70 reads (CALL 0x40D390 at 0x40BB9A: tick counter x 100/30) is scaled by 30/rate, so voice-synced lines (the apartment radio) keep pace with the voice; reads the rate, no F7 switching
scene_jump     = 0   ; 1 = the cutscene motion stream (0x560860) does not blend across a jump between two 30 Hz frames: CALL 0x41B9C0 at 0x5604DC (position, more than 40 units) and CALL 0x41C370 at 0x5605FC (rotation, more than 60 degrees) and CALL 0x41C6C0 at 0x56067C (rotation channel type 13, int16, scene version >= 1) go to DLL wrappers that use frac 0 above 30 Hz; the subway escalator steps and camera cuts (docs/validation/10-scene-jump-2026-12-01.md)
screen_fade    = 0   ; 1 = event screen fade (0x0137F98C level / 0x0137F990 target / 0x0137F988 speed): the five _ftol speed calls (0x4CD25D, 0x4CD2A9, 0x4D08C8, 0x4D0A49, 0x4EE04E) return the stock 30 Hz speed x 30/rate (a fraction as a negative 8.8 value) and CALL 0x565CD0 at 0x4EFC07 goes to a DLL stepper that accumulates it (docs/validation/10-screen-fade-2026-12-01.md)
knock          = 0   ; 1 = the window-knock jolt (0x010A57D0, read by the overlay 0x54C690 once per tick) held rate/30 ticks: CALL 0x55A0C0 at 0x54C6AC to a DLL wrapper, FILD at 0x54C703 reads the held value
move           = 0   ; 1 = thresholds on the per-tick forward input p[0] (0x52EEE0: stick x 30/fps) and the weapon-ready step 9.1 scaled to the tick rate: the weapon-ready walk (0x534620, 0x53C9E0) and 0x53CF60, 0x531BF0, 0x537B80
street         = 0   ; 1 = street cars (0x54CD90) and pedestrians (0x550300) outside the window update 30 times per second (DLL callback wrappers)
scene_lock     = 0   ; 1 = the rate key (F7) is ignored while a cutscene plays: the toggle thread watches the scene player frame 0x01076DC0 (0x01076CE0 + 0xE0); it counts as running while the frame moved in the last 30 ticks (ticks with a menu open not counted); a press during a scene is ignored and logged ("rate key ignored during a cutscene"), the player presses it again afterwards; "tick: cutscene running/ended" in the log
menus          = 0   ; 1 = switch to the stock 30 Hz simulation while the top-level state 0x01236D4C is 3 (title), 4 (load/save) or 5 (options), or 6 (in game) with the in-game menu state 0x0107BF54 != 0
clip_time      = 0   ; 1 = 22 player-action CALL 0x55AE60 (clip frame x 1/fps) -> DLL FLD 1/30 (pickup prompt) and the four fps-relative crouch hold frames -> 28; needs anim_fps = 60

[input]
mouse_look     = 0   ; 1 = first-person look 1:1 with the mouse (0x52DBD0 via a wrapper on CALL 0x52E0B0 at 0x52DBE1; silent during a look-at 0x010834C0 or the 0x52E0B0 input gate)
mouse_sens_x   = 100 ; percent of 1/360 rad per count (10..1000)
mouse_sens_y   = 100
pan_invert_x   = 0   ; 1 = flip the pan on that axis (0 = the view follows the mouse)
pan_invert_y   = 0
pan_range_x    = 45  ; pan limit in degrees (5..80); pan_range_y = 25 (5..60)
pan_level      = 0   ; 1 = third-person look yaw about the vertical, pitch along the elevation (0x4FEDC0 on the level aim)
pan_key        = 0   ; F1..F24 or a virtual-key code (0xA4 = left Alt): hold it and move the mouse to pan the third-person camera (0x5033C0, 0x503EA0)

[keys]
rate_toggle    = F7  ; 60 <-> 30 Hz in game; each key is F1..F24 or a virtual-key code, 0 = off
watch          = 0   ; [debug] watch/exec capture (dev inis use F6)
redraw_cycle   = 0   ; [interp] redraw_targets mode (F8)
blend_cycle    = 0   ; [interp] blend / replay / stock (F9)
mark           = 0   ; [telemetry] marker row (F11)
report         = 0   ; write a bug report file (F12 in the shipped ini; see "Bug report")
quicksave      = 0   ; dev: save anywhere into [dev] quicksave_slot, free play only (see "Quick save")

[osd]
rate           = 0   ; 1 = after the rate key, a line in the top-right corner for ~2 s: "60 Hz" / "30 Hz", "60/30 Hz switch blocked during cutscene" (scene_lock, amber), "60 Hz after the menu"; see "On-screen message"
quicksave      = 0   ; 1 = dev: after [keys] quicksave, "Saved to slot N" for ~2 s, or in amber why not ("Quick save refused: a menu is open"); see "Quick save"

[dev]
skip_intro     = 0   ; 1 = dev: boot to the title menu (0x42CCF1) and no attract movie (0x52A8AB); any tick rate
quicksave_slot = 0   ; 1..30: the save slot [keys] quicksave writes (overwrites it); 0 = off
quicksave_label = 0  ; 1 = dev: that slot's row in the save/load list reads "Quick save HH:MM" (site dev-quicksave-label; see "Quick save")
quicksave_menu = 0   ; 1 = dev: the quick save key opens the game's save screen anywhere; Shift + key writes quicksave_slot (see "Quick save")
quickload = 0        ; 1 = dev: [keys] quickload opens the save screen as a load list; Shift + key loads the latest save (site dev-quickload-confirm; see "Quick save"); 2 = the same without the title

[debug]
watch1         = 0   ; hex address: F6 arms a hardware write watch on the main thread and logs the writers (observe only)
watch2         = 0   ; a second address for the same watch
exec1          = 0   ; hex address of a function: F6 also logs its callers and first two arguments (execute breakpoint)
exec2          = 0   ; a second function
site_hits      = 0   ; 1 = count how often the game reaches each patch site that calls into the DLL (every `call` site and the callback pushes), split by the rate at the time; the counts per key and per site go to the log at exit and with the [keys] report file (src/sitehits.c, observe only)
crash_log      = 0   ; 1 = a vectored exception handler logs a crash in the exe (address, registers, code bytes, return addresses into the exe on the stack) to sh4_60fps.log, then lets the game crash as before (src/crashlog.c)
watch_file     = 0   ; 1 = also arm the write watch while sh4_60fps_watch.txt (one or two hex addresses) exists in the game folder, and disarm and log the writers when it is removed; for heap addresses a script finds at run time (local/scripts-2026-12-01/stepwatch.py)
trace1         = 0   ; hex address: log every change of this dword with time and tick (trace1..trace4, observe only)
dialogue       = 0   ; 1 = log every subtitle line change / clear / re-arm and the line-script steps as "dlg:" (observe only)
cam            = 0   ; 1 = log the third-person camera aim per tick while the pan key is held or the pan is returning, as "cam:" (observe only)
entities       = 0   ; 1 = once a second, log every entity slot whose draw object moved: callback, position, speed per second and per tick, as "ent:" (observe only)

[interp]
camera         = 0   ; item 07 prototype (60/30 split; black frames, Q18)
replay         = 0   ; item 07 replay v0: present each frame twice, the second a replay
blend          = 0   ; item 07 replay v1: the first present blends ticks N-1/N (needs replay = 1; F9 cycles blend/replay/stock)
redraw_targets = 2   ; offscreen targets the replay redraws: 0 none, 1 full-screen (streaks), 2 small (default), 3 all (streaks); F8 cycles
actors         = 0   ; item 08

[telemetry]
csv            = 0   ; item 04
flush_frames   = 600
```

Every key that changes behaviour must be independent, so an A/B run changes exactly one thing.

### What the knobs do (0.9.0)

`[core] enabled` is the master switch. With it at 1, each key maps to sites through a `knob` field
in `data/sites.json` (generated into `Sh4Site.knob`); `src/enginefix.c` only decides whether each
knob is active.

| `enabled` | `present_fps` | `fps_global` | `legacy_130` | `anim_fps` | Sites enabled | Effect |
|---|---|---|---|---|---|---|
| 0 | any | any | any | any | none | Stock. Verify and log only. |
| 1 | 30 | 30 | 0 | 30 | none (unless `window_look`) | Stock; the window fix can be A/B'd alone. |
| 1 | 60 | 30 | 0 | 30 | scheduler | 60/30 split diagnostic (item 07): dt stays 1/30, so dt-scaled motion runs **2× fast**. |
| 1 | 60 | 60 | 0 | 30 | scheduler + fps global | dt matches, but every clip still runs 2× (not recommended). |
| 1 | 60 | 60 | 0 | 60 | scheduler + fps global + animation | **Strategy A baseline**: dt and clips match the 60 Hz tick, the shared `1/30` is untouched. |
| 1 | 60 | 60 | 1 | any | + both 1/30 constants | Old M1 experiment; 48 of 66 readers break, the film grain covers half the screen. |

`[fixes] window_look = 1` adds the window-tail site at any tick rate. `[tick] fade = 1` adds the
loop-fade site whenever `present_fps = 60` (the fade runs in the loop, so the split needs it too);
`[tick] gates = 1` adds the three frame-gate sites only when `fps_global = 60` (the simulation is
actually ticking at 60). One key = one decision; the DLL logs the resulting knob state and warns on
the dangerous combinations.

Only 30 and 60 are accepted; any other `present_fps` is logged and treated as 30. A knob is
all-or-nothing: if one site in a group fails verification, none of that group is written and the log
says `blocked` / `group verify-failed`. `match_dt` is kept as the legacy alias for
`fps_global = 60` + `legacy_130 = 1`, so old test ini files still reproduce the M1 experiment.

After the writes, a one-shot probe thread waits for the loop to store its period in `0x610DDC`, then
reads the period, the QPF (`0x13DC398`), the fps global (`0x5D5248`) and the frame counter
(`0x013DC324`). It reads the engine's own values instead of recomputing them:

```
clock: period=166666 ticks = 16666 us, qpf=10000000, qpc_ok=1
clock: fps_global=60 expected=60 match=yes dt=0.016667 frame=480
```

The probe starts only when a knob is active, and is stopped from `DllMain` detach. Per-frame
telemetry is item 04; this is the item-03 proof that the clock actually moved.

**In-game switch (0.9.1, `src/ticktoggle.c`).** With strategy A active and every site applied,
`F7` (`[keys] rate_toggle`, game window focused) switches between the 60 Hz simulation and stock 30 Hz. A switch
rewrites the scheduler, fps-global, animation, fade and gate sites (`patch_set`, which only
writes over the original or patched bytes) and the live values those sites only set at start-up:
the period `0x610DDC` (`qpf / fps`), the fps global `0x5D5248`, and the animation timebase that
`0x417DF0` derives (`0xED57D4` fps, `0xED57D8` 1/fps, `0xED57DC` 7680/fps). Limits: a clip that
is already playing keeps its cached step (`work+0x38`) until its next clip or rate change, and a
timer already armed in ticks keeps its old length.

**Bug report (0.2.0, `src/report.c`).** With `[keys] report` set, a thread reads a few values
every 2 ms (observe only): the tick counter, the rate, the game state, the in-game menu, world and
scene (`docs/re/BINARY-MAP.md`, "World and scene"), and the player's HP, state, block flag,
animation, forward input and position. It keeps one line per second for the last 60 s (ticks,
the longest gap between two ticks, the values at the end of the second) and every change of the
main values. The key, with the game window focused, writes
`sh4_60fps_report_<date>_<time>.txt` next to the DLL: the values now, the F7 state, both lists
and the log so far (its last 256 KB), and beeps. The log is opened with `_SH_DENYWR` so the
report, or Notepad, can read it while the game runs.

Facing (after 0.2.0): the body yaw `player+0x84` (`0x010A0FA4`, the direction `0x52D710` walks
along), the view heading (row 2 of the camera matrix `0xFD5AC0`), the first-person camera's own
yaw `0x01083514` (set from the view by `0x4FFA80`, turned toward a target by the look-at
`0x4FFDA0`) and the direction of the last step in each second. In the apartment (world 1) a
"walk vs view" change is listed when body yaw minus view heading, rounded to 15°, holds a new
value for 0.3 s. The camera look-at `0x010834C0`, the interaction lock `0x010835D8` and the
interaction step `0x010835DC` (`0x501320`) are listed as changes too.

Fades (after 0.2.1): each per-second line ends with `fade s/l`, the main-loop fade state
`0x0107BF60` (also listed as a change) and its level `0xED5770`, and `scr level>target@speed`, the
event screen fade `0x0137F98C`/`0x0137F990`/`0x0137F988` (a negative speed is the 8.8 fraction
of `[tick] screen_fade`).

**Quick save (after 0.2.1, `src/quicksave.c`, developer).** With `[keys] quicksave` and
`[dev] quicksave_slot` (1..30) set, the key writes that save slot from the Present hook, on the
game thread between two frames. It runs the save screen's slot writer `0x56F370(0, step, slot)`
to the end (build the save buffer `0x4FC0E0`, the header `0x4FC300`, write `save\sh4.sav`
through `0x408960`); the save screen's save-count bump `0x56F5F0` is skipped. Only in free play:
game state 6, no in-game menu (`0x0107BF54`, `0x0107BF58`), no look-at, no interaction lock,
player state < 100, no event lock `0xFD5BB0`. It beeps OK when written and an error beep when
refused or failed, and logs why. The slot is loaded from the title screen as usual
(`docs/validation/10-quicksave-2026-12-01.md`). With `[osd] quicksave = 1` (after 0.4.0) the
outcome is also shown as an on-screen message (see below): "Saved to slot N", or in amber
"Quick save refused: <reason>" (the logged reason: not in game, a menu is open, an
interaction, an event or cutscene, ...), "Quick save failed: ..." when the writer faults or
returns an error, and "Quick save off: no save slot set" when `[keys] quicksave` is set without
`[dev] quicksave_slot` (no beep in that case, as before).

With `[dev] quicksave_label = 1` (after 0.4.0) the slot's row in the save/load list reads
"Quick save HH:MM" (local time of the quick save) instead of a place name. The list
(`0x56FF20`) names a row by a place label, message `label + 0x12D` drawn by `CALL 0x50B580`
at `0x5700C5`; the label comes from a place table (`0x56F760`) and is often wrong for a save
made away from a save point. After a written quick save the key records the slot, its play time
(slot header `+0x04`) and the time in `sh4_60fps_quicksave.txt` next to the DLL. The site
`dev-quicksave-label` redirects that call to `quicksave_label_thunk`, which draws the text with
the list's glyph drawer `0x559E70` (then `0x5573D0(0)`, as `0x50B580` does) only when the row is
the recorded slot and its play time still matches; every other row, and a later normal save into
the slot, goes to `0x50B580` as before. The DLL builds the glyph buffer itself in the
proportional font the place names use (code `0x100 - c`, space 0, as the parser `0x5560F0`
does after `\h`); plain text through `0x556730` came out in the larger fixed-width cells, and a
raw lowercase `e` would end the string there. The save file is not changed, so the label
disappears with the DLL or the key off.

With `[dev] quicksave_menu = 1` (after 0.5.2) the key opens the game's own save screen, the
one the red notebook in room 302 opens, so any slot can be picked; Shift + the key still writes
`quicksave_slot` directly. Between two ticks the DLL does what the notebook does: the setup
`0x4CCD60` (fade sprite, helper entity `0x00FD1578`), `0x4141A0` (`0x00ECB210 = 0`), the menu
request `0x4F8DD0` (mode 1) and the save callback `0x4CCDC0` stored by `0x4F8E40`. While the
screen is open the in-game menu runs the callback every tick; when it sets `0x00FD1577` the
frame hook clears the fade `0x00FD1570` and calls `0x4141B0`. Refused like the quick save
outside free play, and also while `0x0107BF50` (menus allowed) is 0. The entry bytes of the
seven functions it calls are checked at start-up; a mismatch turns it off with a log line.
Findings: `docs/architecture/TICK-HUNT.md`, phase 6.

With `[dev] quickload = 1` and `[keys] quickload` (after 0.5.2) the key opens the same save
screen as a load list: the site `dev-quickload-confirm` sends the list's confirm call
(`CALL 0x56F940` at `0x571316`, made only when confirm is pressed in state 7 of `0x571130`) to
`quickload_confirm_thunk`, which records the slot when its header is used (else the game's
buzzer `0x9C44`), sets the screen to state 8 (close) and saves nothing; Esc leaves the game as it
was. Shift + the key takes the card directory's latest slot (`0x0107C1A4`, set by `0x4FC300`).
The load follows the game's own path: the main loop's quit fade (`0x0107BF60 = 1`,
`0x0062FFE0 = 1`, as the pause menu's quit) into the title; when the title menu `0x52A760` waits
(stack `[3, 2, 3]`) the DLL writes what its case 3 writes for item 2, "Load" (`0x00655284 = 2`,
`0x00655280 = 4`, `0x01093ADC = 2`, timer and fade step) and sets the state to 4; when the load
screen `0x571B40` shows its list (`[4, 2, 7]`) it sets the cursor `0x013D1A0C` and the state to
100, as confirming a slot does. A stage that does not arrive within 60 s stops the quick load
with a log line.

Outside free play (after 0.7.0, `docs/validation/12-quickload-death-2026-12-05.md`) the key
is also taken in four places; the key alone ends in the game's own load list, Shift + the key
loads the latest slot:

- **Henry dying**: HP `0x010A0F28` <= 0, player state 100 or 101 (the death clip, then its
  end), stack `[6, 2, 1, n]` with n not 0 or 3, no menu, loop fade 0. The DLL sets the quit fade
  to its last state (`0x0107BF60 = 3`, overlay alpha `0x00ED5770 = 0x80`), so the teardown at
  `0x415163` runs on the next loop pass: the game cannot start its own exit (stack
  `[6, 2, 1, 3]`) halfway through a 32-pass fade. Shift + key then loads as in free play (direct
  with `quickload = 2`); the key alone goes through the title.
- **After the death**: HP <= 0 and the game's own exit under way (`[6, 2, 1, 3]`,
  `[6, 2, 2..]`, `[6, 3]`, observed 12:08:05–12:08:10 in the 2026-12-05 run). The DLL changes
  nothing; it waits for the title (state 3) and goes on from there through the title.
- **Title** (state 3): the title steps above, from "Load".
- **The game's load list** (`[4, 2, 7]`): Shift + key sets the cursor and state 100.

With `[dev] quickload = 2` the load skips the title (about 2 s from key to play,
`docs/validation/11-quickload-direct-2026-12-03.md`). The quit fade is the
same. Its teardown in the main loop (`0x415163`–`0x4151B7`: `0x414A00`, stack cleared to `[3]`,
sound and file loader reset) is followed directly by `Present`, so the frame hook runs when the
world is gone and the title has not had a tick. There the DLL

1. reads the slot with the load screen's reader `0x56F220(0, step, slot)`, which decodes it into
   the staging buffer `0x0107CD70` (the work buffer `0x0107CD68` is lent as for the quick save);
2. writes what the load screen's states 100 and `0x67` write (`0x013D1A0C`/`0x013D1A9C` = slot,
   `0x013D1AC4` = 0, slot header `+0x1C`/`+0x24`/`+0x25` → `0x013D1A90`/`0x013D1AA0`/
   `0x013D1A68`), what the title sets for "Load" (`0x00FD5A74 = 1`, `0x00FD5A78 = 0`) and what
   state 4 sub 0 sets (`0x006E8E88 = 1`);
3. sets the stack to `[4, 2, 998]`.

On the next tick the game runs the load screen's last step itself (`0x5729DE`: `0x414A00`,
`0x4F53F0`, stack `[6, 2, 1, 0]`, `0x00FD5A74 = 1`); it returns before the screen draws, so none
of its textures are needed. State `[6, 2, 1, 0]` (`0x4FA4B0`) then applies the staged save with
`0x4FC5B0`, as after any load. The options are not read again. A cleared-game save (place label
`0x12`, the load screen asks what to load), options never read from the save file
(`0x013D1970 = 0`), a failed read or a code mismatch at start-up falls back to the way through
the title. The log has the game heap's use (`0x011B6000`/`04`/`08`) after the quit and in play:
each `0x414A00` allocates the model pools again, which the game itself does not give back
(333 KB per load, by either way; `[fixes] load_memory` stops it).

**On-screen message (0.4.0, `src/osd.c`).** With `[osd] rate = 1` the rate key shows a
short line in the top-right corner for 2 s (the last 0.4 s fades out): the new rate ("60 Hz",
"30 Hz"), "60 Hz after the menu" when a menu holds 30 Hz, and in amber
"60/30 Hz switch blocked during cutscene" when `[tick] scene_lock` ignores the key, or
"60/30 Hz switch failed" when the loop does not use QPC. The toggle thread only stores the text
(`osd_show`, under an SRW lock); the drawing happens on the render thread in the `Present` hook
of `src/telemetry.c`, which wraps the device when `[osd] rate` or `[osd] quicksave` is on even
with telemetry off. `[osd] quicksave` uses the same box for the quick save key
(`osd_show_quicksave`, called from `quicksave_on_frame` after `Present`, so it appears on the
next frame); each key only gates its own messages, and a newer message replaces the one shown.
Right before the game's `Present` (after its `EndScene`), `osd_draw` calls the device's own
methods (the unwrapped vtable, so the replay recorders never see it):

1. `GetStreamSource(0)` (kept by hand: `DrawPrimitiveUP` clears stream 0) and
   `CreateStateBlock(D3DSBT_ALL)`, which captures the game's state;
2. `BeginScene`, a viewport over the whole current render target (its `GetDesc` size, so it
   works in a window and in full screen at any resolution), FVF `XYZRHW | DIFFUSE`, no texture,
   no pixel shader, z, fog, lighting, stencil and alpha test off, alpha blend `SRCALPHA` /
   `INVSRCALPHA`;
3. one `DrawPrimitiveUP` triangle list: a dark box (alpha 0xA0) and one quad per run of lit
   pixels of a built-in 5x7 font, scaled by `height / 270` (at least 2: 4 px per font pixel at
   1080 lines);
4. `EndScene`, `ApplyStateBlock`, `DeleteStateBlock`, `SetStreamSource(0)` back.

The state block lives for one frame only, so nothing of ours exists across a device `Reset`.
When `CreateStateBlock` fails (a pure device) the message is switched off for the run and the
log says why. Nothing is drawn while no message is showing.

```
tick: stock 30 Hz simulation (rate key) at frame 845: period=333333 fps=30 anim step=256, 8/8 sites switched
tick: 60 Hz simulation (rate key) at frame 1030: period=166666 fps=60 anim step=128, 8/8 sites switched
```

## Install and uninstall

**Release zip.** `tools\package-release.ps1` builds `dist\sh4-60fps-<version>.zip`: the DLL as
`sh4_60fps.dll`, the ini, `docs\README.txt`, the license and two batch files. In the game folder,
`sh4_60fps_install.bat` renames the current `d3d8.dll` to `d3d8_upstream.dll` (only when that name
is free), copies `sh4_60fps.dll` to `d3d8.dll` and writes the marker `sh4_60fps.installed`; run
again, it only replaces `d3d8.dll`. `sh4_60fps_uninstall.bat` needs the marker, deletes
`d3d8.dll` and renames `d3d8_upstream.dll` back. Both refuse while the game runs.

**Development.** `tools\install.ps1` follows the scenario table in `docs/re/INSTALLED-STACK.md`: it hashes the
occupant of the `d3d8.dll` slot, accepts SH4Framework or the GOG wrapper (full hashes in
`docs/re/INSTALLED-STACK.md`), renames it to `d3d8_upstream.dll`, installs the proxy, creates the ini
if it is absent, and writes `sh4_60fps.install.json`. That manifest records the DLL hash, the
previous occupant and a snapshot of every top-level `.dll`/`.exe`/`.ini` plus `plugins\**\*.dll`.

`tools\uninstall.ps1` refuses to run while the game is open, restores the occupant from
`d3d8_upstream.dll`, removes the ini (only when the installer created it), the log and the manifest,
and compares the module-stack hashes with the snapshot. It exits non-zero on any drift. The installer
owns only these names: `d3d8.dll`, `d3d8_upstream.dll`, `sh4_60fps.ini`, `sh4_60fps.log`,
`sh4_60fps.install.json`, plus the transient `d3d8.new.dll` staging file used to replace the proxy
atomically. If the copy, ini or manifest step fails, the installer puts the previous `d3d8.dll` back.

## Logging

Plain text, `sh4_60fps.log` next to the DLL, flushed per line, `YYYY-MM-DD HH:MM:SS.mmm [thread]`
prefix. One excerpt from the skeleton (paths shortened):

```
2026-11-25 16:38:24.818 [29612] sh4-60fps 0.2.0 loaded
2026-11-25 16:38:24.818 [29612] dll: <game>\d3d8.dll size=148992 sha256=b028fd23...
2026-11-25 16:38:24.820 [29612] build: SILENT HILL 4.exe size=2793472 sha256=1f84...6833 match=yes
2026-11-25 16:38:24.820 [29612] chain: upstream <game>\d3d8_upstream.dll size=41472 sha256=2fe5...
2026-11-25 16:38:24.820 [29612] ini: core.enabled=0 core.log=1
2026-11-25 16:38:24.820 [29612] core: enabled=0, verify and log only
2026-11-25 16:38:24.820 [29612] site sched-period-divisor   ok    VA 0x00414EFB  1E (disabled)
2026-11-25 16:38:24.820 [29612] site fps-global-init        ok    VA 0x0040316F  1E 00 00 00 (disabled)
2026-11-25 16:38:24.820 [29612] site dt-const-rdata         ok    VA 0x005B7E80  89 88 08 3D (disabled)
2026-11-25 16:38:24.820 [29612] site dt-const-inline        ok    VA 0x004116BB  89 88 08 3D (disabled)
2026-11-25 16:38:24.820 [29612] sites: 4/4 verified, 4 disabled
2026-11-25 16:38:24.820 [29612] patches: 0 applied, 4 disabled
2026-11-25 16:38:24.829 [29612] chain: loaded upstream <game>\d3d8_upstream.dll
2026-11-25 16:38:24.829 [29612] proxy: Direct3DCreate8(0x000000DC) -> upstream
2026-11-25 16:38:39.629 [29612] process exit
```

An enabled site replaces `(disabled)` with `original -> patched`:

```
site sched-period-divisor   ok    VA 0x00414EFB  1E -> 3C
```

A warning goes to `OutputDebugString` too, so a crash dump can be correlated.

## Restore and unload

Best effort only: restore the original bytes in `DLL_PROCESS_DETACH`. The game exits through
`ExitProcess` in practice, so the restore is a courtesy for a dev loop, not a guarantee. Never rely
on it for correctness.

## What this DLL must not do

* Write to the exe, the saves, or GOG's files (`dxcfg.ini`, `goginput.ini`).
* Replace `d3d8.dll` without chaining to the original — the GOG wrapper provides the game's display
  options, and the OTSMod plugin expects the game as it is.
* Allocate in the game's address space without a documented owner: everything the DLL allocates is
  freed on detach, or lives for the process lifetime and is listed in one place.
* Touch input, saves, or the script/event data. This project changes presentation, not content.

## Implementation status (2026-11-25)

Items 02 and 03 are implemented in `src/`: `d3d8.def`, the generated `sites.h`, `log`, `ini`, `path`,
`hash` (SHA-256 through CNG), `chain`, `patch`, `clock`, `proxy` (the four exports) and
`enginefix.c` (`DllMain`). `build.bat` builds the proxy with the static CRT (`/MT`); `build.bat probe`
builds the throwaway plugin probe under `src/probe/`.

The export signatures are not guesses: the installed GOG wrapper's implementations return with
`ret 4` (`Direct3DCreate8`), `ret 10h` (`ValidatePixelShader`, 4 args), `ret 14h`
(`ValidateVertexShader`, 5 args) and `ret` (`DebugSetMute`, no args), and a `__stdcall` export must
pop exactly what its caller pushed. `src/proxy.c` and `src/d3d8.def` follow that.

Not implemented yet: telemetry (item 04) and every hook (05 onward). The knob mapping is complete;
the audit of `0x5B7E80`'s readers is not, so `match_dt` stays an experiment. See
`docs/validation/02-dll-skeleton-2026-11-25.md` and `docs/validation/03-time-base-knobs-2026-11-25.md`.
