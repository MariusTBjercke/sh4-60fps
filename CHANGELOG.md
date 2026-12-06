# Changelog

## [0.8.2] - 2026-12-06

Gamepad vibration now lasts as long at 60 Hz as at 30 Hz, and the mod changes nothing on an exe other than the GOG build it was
verified on. From the owner's test runs towards 1.0.0 (`docs/validation/13-key-evidence-2026-12-05.md`).

### Added

- `[debug] site_hits` (developer, off): counts how often the game reaches each patch site that calls into the DLL, split by rate, and
  writes the counts per key and per site to the log at exit and with the F12 report. For the owner's test runs before 1.0.0
  (`docs/validation/13-key-evidence-2026-12-05.md`).

### Changed

- On any exe other than the GOG build the mod was verified on (size and sha256 of the running exe, whatever its file name), the mod now
  changes nothing in the game: the ini is ignored, no patch site is read or written, F7 is off, and the log says so. Before, each site
  whose bytes matched was applied, which on another build could give 60 Hz with some fixes missing.

### Fixed

- At start-up the DLL wrote one word of game memory (the `[interp]` prototype's flag `0x00ED576C`) even with `[interp]` off. It is now
  written only when the prototype runs. Harmless on the GOG build (the word is 0 there), but on another exe it can fault while the DLL loads (it did in a test host,
  `docs/validation/13-build-check-2026-12-05.md`).
- `[tick] rumble` had no effect in free play: the game steps the gamepad vibration from its per-tick list of free play
  (`0x62BC90`), not from the two calls the key patched, so a vibration still lasted half as long at 60 Hz. The list entry is now
  patched as well (new site `tick-rumble-list`); owner: the vibration feels the same at 60 and 30 Hz
  (`docs/validation/13-key-evidence-2026-12-05.md`).
- `[debug] site_hits` printed `key none` for the `screen_fade` sites; the same name is used when a group of sites fails its check.

## [0.8.1] - 2026-12-05

A fix for a crash at the start of the last fight at 60 Hz. The owner has now played the game through to its end at 60 Hz, and the last fight
at both 60 and 30 Hz (`docs/validation/12-last-fight-2026-12-05.md`).

### Fixed

- `[tick] walkers`: the game could crash at the start of the last fight at 60 Hz (about every other try). Eileen's first tick there was
  held, so her first clip was never picked (`docs/validation/12-finale-crash-2026-12-05.md`).

### Changed

- `[tick] enemy_rolls`: Walter stopped on his walk twice as often at 60 Hz (one more roll, `0x4A250B`). Found in a pass through the last fight
  (`docs/validation/12-final-fight-2026-12-05.md`). On in the owner's play of the fight; the roll itself was not measured.
- Developer quick load: Shift + key at the title before any save is known now says "load a save first"; the old message was cut off. The
  on-screen font has `;` and `'`, and `p` and `q` sit on the line like the other small letters.

## [0.8.0] - 2026-12-05

A second round through the game's code (`docs/validation/12-second-round-2026-12-05.md`). The water wheel, the torch, the first-person turn to a
chest and the ghosts' attack rate are tested in game; the rest comes from the code and has not been compared in game. The new keys are on in the
shipped ini; each can be turned off on its own.

### Added

- `[tick] walkers`: Eileen's walk in the last fight and the character that follows Henry in the subway world. Both moved, turned and waited per
  frame, so at 60 Hz Eileen reached the end of her walk in half the time.
- `[tick] grab`: shaking off an enemy's grab took more movement at 60 Hz than at 30 Hz.
- `[tick] medallion`: the least damage the Saint Medallion does to a ghost was doubled at 60 Hz.
- `[tick] dogs`: dogs turned, weaved and moved their heads twice as fast, gave up a chase too early, and their footsteps were started twice.
- `[tick] look_at`, `[tick] camera`, `[tick] henry`: the first-person turn to an object, the third-person camera's height, and Henry's idle animation,
  breathing and head turn at their 30 Hz speed.
- `[tick] play_time`: the save list showed twice the time played at 60 Hz. The save file is not changed.
- Developer `[keys] quickload` also works while Henry dies, after his death, at the title and in the game's load list: the key opens the
  load list, Shift + the key loads the latest save (`docs/validation/12-quickload-death-2026-12-05.md`; tested by the owner).

### Changed

- `[tick] enemy_rolls`: six more random choices (ghosts that attack or come out of walls, a slug, a flying enemy), a stutter and a contact hit.
- `[tick] screen_fade`: 17 more fades with a fixed speed per frame.
- `[tick] effects`: film grain and noise levels, muzzle flashes, a fading figure and smoke. `[tick] objects`: the rotating parts in the last fight. `[tick] hp_bar`: the shake after a hit.

### Fixed

- The wheel at the bottom of the water prison turned twice as fast at 60 Hz (`[tick] objects`, new sites `tick-objects-wheel-*`;
  `docs/validation/12-water-wheel-2026-12-05.md`).
- The flame of the torch in the forest world trailed only half as far behind a moving torch at 60 Hz (`[tick] effects`, new sites
  `tick-effects-flame-*`; `docs/validation/12-torch-2026-12-05.md`).

## [0.7.0] - 2026-12-04

The eleven new `[tick]` keys below are on in the shipped ini although they have had little testing in game: versions before
1.0.0 are experimental. Each can be turned off on its own.

### Added

- `[tick] enemy_rolls` (new sites `tick-enemy-roll-*`; `docs/validation/11-enemy-rolls-2026-12-04.md`): 23 more dice rolls that enemies make
  on every frame, which come up twice as often per second at 60 Hz, keep their 30 Hz chance per
  second. Read from the code; played with for 1.5 hours at 60 Hz without a crash, not compared with 30 Hz.
- `[tick] crawler` (new sites `tick-crawler-*`; same file): a crawling enemy built like the slugs
  (update `0x476170`, world 2) pauses, turns and moves its tail at the 30 Hz speed. Not yet compared in
  game.
- `[tick] haunting` (new sites `tick-haunting-*`; `docs/validation/11-haunting-2026-12-04.md`): the hauntings in
  room 302 count their age in frames, so at 60 Hz they faded by themselves in half the time, and 30 seconds
  away were enough for a new one instead of 60. Both are now counted as at 30 Hz. The rattling
  windows (`0x54AC50`) moved and sounded twice as fast; they now step 30 times a second. The telephone, clock,
  dolls, television, picture, sofa and the flesh in the fridge counted frames too, and the figure's
  special movements were cut off after one frame at 60 Hz. The age is measured right at 60 Hz (30 a second); the
  rest is not yet compared in game.
- Eight more `[tick]` keys (`docs/validation/11-coverage-2026-12-04.md`), read from the code and not yet compared in game:
  `street_spawn` (how often cars and pedestrians appear outside the window), `wanderer` (a wandering character in
  world 3), `objects` (nine moving scenery objects), `effects` (camera shakes, a fade, the closing eye, an overlay),
  `crossfade` (blends between two animations, for every character), `rumble` (gamepad vibration), `approach` (Henry
  moved and turned to an interaction) and `eileen_pose` (her head and feet).
- Tick hunt: the recorder logs the hauntings in room 302 once a second, and the report shows how fast they age.

### Fixed

- Eileen read the texts written in blood in the forest world faster than the text followed: at 60 Hz the text ran at half
  speed. `[tick] dialogue` and the new `[tick] eileen` of 0.6.0 both corrected the same counter. `dialogue` now
  leaves it to `eileen` when both are on (`docs/validation/11-eileen-voice-2026-12-04.md`).
- Tick hunt: the report showed objects with a rounded rotation as turning.

## [0.6.0] - 2026-12-04

### Added

- Developer `[dev] quicksave_menu` (off in the shipped ini;
  `docs/validation/11-quicksave-menu-2026-12-03.md`): the `[keys] quicksave` key opens the
  game's own save screen, the one the red notebook opens, anywhere in free play, so any slot can
  be chosen; Shift + the key still writes `quicksave_slot` directly.
- Developer `[dev] quickload` with `[keys] quickload` (off in the shipped ini; new site
  `dev-quickload-confirm`; `docs/validation/11-quickload-2026-12-03.md`): the key opens the
  save screen as a load list in free play (Esc goes back to the game); a chosen slot is loaded
  through the title without further input. Shift + the key loads the slot saved last.
  `quickload = 2` does the same without going through the title, in about 2 s instead of 10
  (`docs/validation/11-quickload-direct-2026-12-03.md`).

### Fixed

- `[fixes] load_memory` (on in the shipped ini; new sites `fix-load-node-pool`, `fix-load-link-pool`;
  `docs/validation/11-load-memory-2026-12-03.md`): a memory leak of the original game. Every quit to
  the title and every loaded save allocated the model pools again without freeing the old ones,
  333 KB of the game's 64 MB heap per load, so a very long session with many loads could run out.
  The old pools are now used again, and the heap stays the same size from load to load.
- The developer quick save wrote through a stale work buffer pointer (`0x0107CD68`) after a save had
  been loaded: the game's load screen leaves it pointing into heap memory that the loaded world
  takes again, and the writer fills 23 KB there. It now always uses a buffer of its own.
- `[tick] spring` (on in the shipped ini; new sites `tick-spring-*`;
  `docs/validation/11-spring-2026-12-02.md`): the creatures seen through the peephole in world 4
  swayed twice as fast at 60 Hz. Their sway runs on the spring `0x4216D0`, stepped once per frame
  with a random kick and no time step. It now starts with a jump to a stub that, above 30 Hz,
  sets the damping, stiffness and kick for a shorter step, so the spring swings and shakes as at
  30 Hz. The same spring has 24 other callers, most of them in enemy code. The creatures' height
  decay and the way their legs follow (`0x4AC930`) are scaled too.
- `[tick] slug` (on in the shipped ini; new sites `tick-slug-*`;
  `docs/validation/11-slug-2026-12-03.md`): the slugs on the floor in the apartment world paused
  and started again twice as often at 60 Hz, and swung from side to side faster. While crawling
  they roll for a pause every frame, and they turn their body by a fixed angle every frame. The
  roll now goes through the ghosts' wrapper, the turn is scaled by 30/rate, and their tail
  follows and stiffens at the 30 Hz speed.
- `[tick] giant_head` (on in the shipped ini; new sites `tick-giant-head-*`;
  `docs/validation/11-giant-head-2026-12-03.md`): the eyes of the giant head in the hospital shook
  twice as fast at 60 Hz. They get a new random direction around the player on every frame. That now
  happens 30 times a second.
- `[tick] eileen` (on in the shipped ini; new sites `tick-eileen-*`;
  `docs/validation/11-eileen-2026-12-04.md`): at 60 Hz Eileen walked in fast dashes with stops between
  them, changed her mind twice as often, and recovered and worsened twice as fast. Her update counts
  nearly everything in frames. Her decisions now run 30 times a second, as at 30 Hz, while she still
  walks and animates at 60.

## [0.5.2] - 2026-12-02

### Fixed

- `[tick] wall_attack` (on in the shipped ini; new sites `tick-wall-roll-*`;
  `docs/validation/11-wall-attack-2026-12-02.md`): the enemies that come
  out of the walls in world 2 (update `0x49D0C0`) left their hiding state about twice as often
  at 60 Hz. While hidden (state 2, `0x49D270`) they roll `0x4215D0` every frame: 1 % to show
  themselves, 10 % to strike when the player is 360–700 units away, 0.3 % otherwise. The roll
  goes through the ghosts' wrapper, so the chance per second is the stock one. The time they
  stay out (state 3) is already counted in seconds.
- `[tick] flame` (new sites `tick-flame-entity-jmp-op`, `tick-flame-entity-jmp`;
  `docs/validation/11-flame-entity-2026-12-02.md`): candles that are entities of their own (the
  row of candles at the rock in world 3) still flickered twice as fast at 60 Hz, because the slot
  walker calls the flame step `0x5461D0` directly and the fix only held its call at `0x508399`.
  The function itself now starts with a jump to the hold, so every caller is covered.
- `[tick] scene_lock`: a short scene that loops while the player walks around (at the rock in
  world 3) kept F7 blocked as if a cutscene were playing. A scene that starts over at the same
  end frame as its previous run now counts as a loop and does not block the key.
- `[tick] scene_jump` (new site `tick-scene-jump-rot16`): scenes whose header version is 1 or
  more blend rotation channel type 13 through `0x560660` → `0x41C6C0` (int16 quaternions), a
  path the jump guard did not cover, so a camera cut there could be drawn halfway for one frame
  at 60 Hz. Found by an audit of the call sites the fixes redirect; not yet seen in game.

## [0.5.1] - 2026-12-02

### Fixed

- `[tick] ghost_attack` (on in the shipped ini; new sites `tick-ghost-roll-*`;
  `docs/validation/11-ghost-attack-2026-12-02.md`): the ghosts in world 2 picked their
  next move (and made their sounds) about twice as often at 60 Hz. Six of their decisions are a
  dice roll every frame (`0x4215D0`, chance 0.1 %–1 %); the roll is now scaled by `rate / 30`,
  so the chance per second is the stock one. Their movement and the 5-second life drain were
  already timed in seconds.
- Developer quick save (`[keys] quicksave`): failed with "the save writer faulted" after the
  game's own save/load screen had closed, because the writer's work buffer `0x0107CD68` only
  exists while that screen is open. The DLL now lends it a buffer for the call.
- `[tick] voice_sync` (on in the shipped ini; new site `tick-voice-position-call`;
  `docs/validation/11-voice-sync-2026-12-02.md`): the subtitles of the radio in the
  apartment ran twice as fast at 60 Hz and the broadcast was cut off early. The game follows the
  voice with a play position counted in frames (`0x40D390`, frames × 100 / 30); that position
  is now scaled by `30 / rate`.

## [0.5.0] - 2026-12-02

### Added

- `[osd] quicksave` (developer, off in the shipped ini): after the developer quick save key
  (`[keys] quicksave`) the top-right box of `[osd] rate` shows "Saved to slot N", or in amber why
  nothing was saved ("Quick save refused: a menu is open", "... an event or cutscene is running",
  "Quick save failed: ...", "Quick save off: no save slot set"). The beeps stay.
- `[dev] quicksave_label` (developer, off in the shipped ini; new site `dev-quicksave-label`):
  the quick save slot's row in the save/load list reads "Quick save HH:MM" (the time of the
  quick save, in the place names' font) instead of a place name, which was often wrong away from a save point. The time is
  kept in `sh4_60fps_quicksave.txt` next to the DLL; the save file is not changed.
- `[debug] crash_log` (developer): on a fatal exception inside the game's code, the log gets the
  address, registers, code bytes and the return addresses found on the stack (at most 3 blocks
  per run). The game's own crash handling runs as before.

### Fixed

- `[fixes] candle` (on in the shipped ini; new site `fix-candle-place-frame-call`;
  `docs/validation/11-candle-2026-12-02.md`): the game crashed when Henry set down
  a Holy Candle at 60 Hz. The place-candle action checks for clip frame 28; a clip frame lasts two
  ticks at 60 Hz, so it placed the candle a second time with the hand candle already freed.
- `[tick] flame` (on in the shipped ini; new sites `tick-flame-candle-call`,
  `tick-flame-scene-call`; `docs/validation/11-flame-2026-12-02.md`): the flame and the
  blinking glow of a placed Holy Candle, and the scene flames that use the same sprites, animated
  twice as fast at 60 Hz. Their frame now steps 30 times a second at any rate.

## [0.4.0] - 2026-12-02

### Added

- `[osd] rate` (on in the shipped ini; `docs/validation/11-osd-rate-2026-12-02.md`): after the rate key (F7) a short line in the
  top-right corner shows the new rate, "60 Hz" or "30 Hz", for about 2 seconds. When
  `[tick] scene_lock` ignores the key during a cutscene it says "60/30 Hz switch blocked during
  cutscene"; inside a menu it says "60 Hz after the menu" (or 30). Drawn by the DLL's `Present`
  hook in its own scene and state block, so the game's picture and render state are untouched.

### Fixed

- `[tick] dog_motion` (on in the shipped ini): the dogs in world 2 ran, lunged and jumped about
  twice as far and fast at 60 Hz. Their mover (`0x48CF30`) adds a clip's move per clip frame once
  per tick; it now adds `30 / rate` of it (`docs/validation/11-dog-motion-2026-12-02.md`). Their
  turning is still faster at 60 Hz.
- `[tick] dog_attack` (on in the shipped ini; `docs/validation/11-dog-attack-2026-12-02.md`): the dogs attacked and dodged about
  twice as often at 60 Hz. Four dice rolls are made once per tick (`rand() % 30` before an attack
  in state 19 `0x48FD60`, `% 10`/`% 15`/`% 45` in the evade check `0x48DD40`); their divisors are
  doubled at 60 Hz, so the chance per second stays the stock one.

## [0.3.0] - 2026-12-01

### Fixed

- `[tick] anim_step` (on in the shipped ini): every animation clip advances at its stock speed at
  60 Hz. Loops that started during a load screen or a menu ran twice as fast: the subway escalator
  and the ceiling fans (`docs/validation/10-anim-step-2026-12-01.md`).
- `[tick] screen_fade` (on in the shipped ini): cutscene fades whose speed rounded down to 0 at
  60 Hz never finished, so part 2 of the toilet scene in the subway stayed black. They now take
  the same time as at 30 Hz (`docs/validation/10-screen-fade-2026-12-01.md`).
- `[tick] scene_speed` (on in the shipped ini): cutscenes set up while the game ran at 30 Hz, such as
  Henry's crawl into the hole after loading a save, ran twice as fast at 60 Hz. Cutscenes now run at
  their own speed at any rate, also after F7 (`docs/validation/10-scene-speed-2026-12-01.md`).
- `[tick] scene_jump` (on in the shipped ini): in cutscenes the subway escalator steps no longer jump
  back for one frame every 1.8 seconds at 60 Hz. Recorded cutscene motion is no longer blended
  across a jump, such as the steps wrapping round or a camera cut
  (`docs/validation/10-scene-jump-2026-12-01.md`).

### Added

- `[tick] scene_lock` (on in the shipped ini): the rate key (F7) does nothing while a cutscene plays,
  so a switch can no longer break a scene. Press it again afterwards
  (`docs/validation/10-scene-lock-2026-12-01.md`).
- `[keys] quicksave` with `[dev] quicksave_slot` (developer, off): save anywhere in free play into
  a chosen slot, loaded from the title screen as usual (`docs/validation/10-quicksave-2026-12-01.md`).
- `[debug] watch_file` (developer, off): arms the write watch on addresses a script writes to
  `sh4_60fps_watch.txt` while the game runs.

### Changed

- The bug report lists the main-loop fade and the cutscene screen fade once per second.

## [0.2.1] - 2026-12-01

### Fixed

- `[input] mouse_look` no longer turns Henry while the game turns the view to something (a look-at,
  such as after clicking the chest) or has locked the look. Turning the mouse then left the walk
  direction and the view apart for good, and could leave the game waiting before the chest opened
  (`docs/validation/10-look-lock-2026-12-01.md`).
- `[tick] knock` (on in the shipped ini): the view jolt when you knock on the apartment window lasts
  33 ms at 60 Hz as at 30, instead of half as long (`docs/validation/10-knock-2026-12-01.md`).

### Changed

- The bug report shows Henry's body yaw (the direction a walk goes), the view heading and the
  first-person camera yaw, and lists when the walk direction and the view drift apart in the
  apartment ("walk vs view").

## [0.2.0] - 2026-12-01

### Added

- `[keys] report` (F12 in the shipped ini): writes `sh4_60fps_report_<date>_<time>.txt` next to
  the game and beeps. The file holds the current world, scene, game state, rate and player values,
  one line per second and every change of the main values over the last 60 seconds, and the log.

### Changed

- `sh4_60fps.log` can be read while the game runs.

## [0.1.0] - 2026-11-30

First public release: Silent Hill 4: The Room (GOG, `SILENT HILL 4.exe` 1.0.0.1) with a real 60 Hz
simulation and picture.

### Added

- A `d3d8.dll` proxy that loads the previous `d3d8.dll` (GOG's DirectX wrapper or sh4modloader's
  framework) as `d3d8_upstream.dll`. It checks the original bytes of each of its 103 patch sites
  before writing and never changes a game file. Patches whose bytes do not match are skipped and
  logged.
- 60 Hz simulation (`[time]`): scheduler period, `dt = 1/60` and the animation clip timebase. The
  shared `1/30` reference constant is left alone.
- `[fixes] window_look`: the crash on the second look out of the apartment window.
- `[tick]`: things the game counts in ticks keep their stock speed at 60 Hz. These cover screen
  fades, particle and hit-effect gates, first-person footsteps and head bob, dialogue pauses, the
  interaction eye, the HP bar blink, the turn rate, player action animations (including the item
  pickup prompt), the title menu, the street outside the window, the peephole and the look
  speed.
- `[tick] move`: Henry can walk with the weapon ready at 60 Hz, with his walk animation. That
  state and a few other checks compared the forward input, which the game scales to a step per
  tick, with fixed limits. The release from an enemy grab keeps its timing too.
- `[tick] menus`: the title, load/save, options and in-game menus run at 30 Hz and switch back on
  close.
- F7 switches between 60 Hz and stock 30 Hz in game.
- `[input] mouse_look`: the first-person look follows the mouse 1:1 (`mouse_sens_x/y`).
- `[input] pan_key`: hold a key (left Alt in the shipped ini) to pan the third-person camera with
  the mouse. `pan_invert_x/y` and `pan_range_x/y` adjust it, and `pan_level` turns the look
  about the vertical.
- `[keys]`: every hotkey can be set in the ini (F1..F24 or a virtual-key code, 0 = off). Only
  F7 is bound by default; the developer keys are off until set.
- `[dev] skip_intro`: skip the logo screens and the intro movie.
- `sh4_60fps_install.bat` / `sh4_60fps_uninstall.bat` for the release zip. The shipped
  `sh4_60fps.ini` turns the 60 Hz set on. Each fix has its own key.
- Developer tools: per-frame telemetry, a Direct3D 8 call census, a record/replay interpolation
  prototype (`[interp]`), and write, call and value watches (`[debug]`).

### Known issues

- Random draws happen per tick, so random events can roll twice as often at 60 Hz. The shake
  while looking out of the window runs fast.
- Loading videos and a few tick-counted effects are not adjusted yet
  (`docs/re/TICK-RATE.md` §5.1).
