# sh4-60fps — agent notes

Frame-rate mod for **Silent Hill 4: The Room** (GOG build, file version 1.0.0.1, 32-bit). It runs
the game's simulation and picture at a real 60 Hz without changing how the game plays. The
repository contains the verified map of the engine's time base, the patch-site table, the tooling
and the DLL: a chained `d3d8` proxy that verifies every site before it writes and keeps each fix
behind its own ini key.

Read this file before anything else. It is written so a fresh session does not have to re-derive
what the first one proved.

## Reading order for a fresh session

1. This file.
2. `docs/re/TIME-BASE.md` — how the 30 Hz clock works, the four knobs, what breaks when they move.
3. `docs/re/BINARY-MAP.md` — every address proven so far, with the evidence behind it.
4. `docs/plans/00-context.md`, `docs/plans/01-definition-of-done.md`, `docs/plans/progress.json`
   and `docs/plans/handoff-prompt.md` — local only (git-ignored); skip them in a fresh clone.
5. `docs/architecture/INTERPOLATION.md` — the approach the plan is built on.
6. `docs/testing/INGAME-PROTOCOL.md` — how a build is tested. There is no CI: a human plays.
7. `docs/re/AGENT-WORKFLOW.md` — when you are about to delegate RE work to subagents.

## Project at a glance

| What | Where |
|---|---|
| Verified patch sites (single source of truth) | `data/sites.json` |
| Site verifier (read-only) | `tools/verify-sites.py` |
| Time-base deep dive | `docs/re/TIME-BASE.md` |
| Address map | `docs/re/BINARY-MAP.md` |
| Prior art and community claims | `docs/re/PRIOR-ART.md` |
| Open RE questions, prioritised | `docs/re/OPEN-QUESTIONS.md` |
| Fan-out RE with subagents, and how to verify it | `docs/re/AGENT-WORKFLOW.md` |
| Installed DLL stack, the chain, and what must not be renamed | `docs/re/INSTALLED-STACK.md` |
| Interpolation design (approach B) | `docs/architecture/INTERPOLATION.md` |
| Strategy A (raise the tick) reconnaissance | `docs/re/TICK-RATE.md` |
| Code that may still be per tick, read from the exe (Eileen, enemy rolls) | `docs/re/TICK-IDIOMS.md` |
| DLL design (injection, patch engine, ini) | `docs/architecture/DLL.md` |
| Telemetry schema | `docs/architecture/TELEMETRY.md` |
| Telemetry analysis | `tools/analyze-telemetry.py` |
| Tick hunt: record a play session, report what runs per tick (60 vs 30, per second) | `tools/tickhunt/`, `docs/architecture/TICK-HUNT.md` |
| In-game test protocol and checklist | `docs/testing/INGAME-PROTOCOL.md` |
| Evidence from test runs | `docs/validation/` |
| Plan, state and handoff (local only, git-ignored) | `docs/plans/`, `docs/local/` |
| Release packaging | `tools/package-release.ps1`, `dist-files/`, `docs/README.txt` |
| Machine paths (git-ignored) | `config.local.toml` (from `config.example.toml`) |

## Status

**0.1.0 is the first public release** (2026-11-30). Versions before it were unreleased
development builds numbered 0.2.0–0.9.33; the validation files and research notes still use those
numbers, and all of that work is in 0.1.0. Their changelog and the full pre-release status log are
kept locally in `docs/local/` (git-ignored).

What 0.1.0 contains (each item has its evidence in `docs/validation/`):

- **Proxy and patch engine** (items 02–04): chains to `d3d8_upstream.dll`, verifies every site in
  `data/sites.json` by bytes, logs every decision; per-frame telemetry (`[telemetry]`).
- **True 60 Hz simulation, strategy A** (item 09, `docs/re/TICK-RATE.md`): scheduler 60 Hz,
  `dt = 1/60`, the animation timebase, the shared `1/30` untouched. Owner-verified: steady 60 Hz,
  full-screen film grain, third-person gait and first-person bob equal at 30 and 60 Hz.
- **Tick-counted fixes** (`[tick]`, all owner-verified): fade, frame gates, step ramp, first-person
  bob, dialogue block wait (`0x44C4D2`), interaction eye, HP bar blink, turn step (mover A
  `0x534590` is live), clip time (pickup prompt), title menu and ash, menus at 30 Hz (state
  `0x01236D4C` 3/4/5, in-game menu `0x0107BF54` != 0), the street outside the window, the
  peephole, the mouse/look steps, and `move` (the per-tick forward input p[0] against fixed
  limits: the weapon-ready walk, `docs/validation/09-stance-2026-11-30.md`).
- **Window-view crash fix** (`[fixes] window_look`, Q15).
- **Input** (`[input]`): 1:1 first-person mouse look (owner-verified); third-person mouse pan
  while a key is held, with `pan_level` (owner: works; the remaining drag is the stock camera's
  inertia `0x4FE890`, `docs/validation/09-mouse-2026-11-30.md`).
- **Hotkeys** (`[keys]`): F7 60 ↔ 30 Hz by default; the developer keys (watch, replay modes,
  telemetry mark; F6/F8/F9/F11 before 0.1.0) are off until set.
- **Diagnostics**: `[debug]` watch/exec/trace/dialogue/entities/cam/site_hits; `[dev] skip_intro`.
- **Bug report key** (0.2.0; `[keys] report`, F12 in the shipped ini): writes
  `sh4_60fps_report_<date>_<time>.txt` with world/scene (`0xFD5A90`/`0xFD5A94`), player values and
  tick timing over the last 60 s plus the log (`docs/validation/10-report-key-2026-12-01.md`).
- **0.2.1** (owner-verified): `[tick] knock`, the window-knock jolt held `rate/30` ticks
  (`docs/validation/10-knock-2026-12-01.md`); `[input] mouse_look` stays still during a camera
  look-at (`0x010834C0`) and under the `0x52E0B0` input gate, which ends the skewed walk after the
  chest (`docs/validation/10-look-lock-2026-12-01.md`); the report shows body yaw, view and drift.
- **0.3.0** (owner-verified, full playthrough from slot 1 to the subway toilet scene):
  `[tick] anim_step`, every clip at its stock speed (loops started at 30 Hz ran 2×: the escalator,
  the fans; `docs/validation/10-anim-step-2026-12-01.md`); `[tick] screen_fade`, cutscene fades
  whose speed rounded to 0 at 60 (`docs/validation/10-screen-fade-2026-12-01.md`); the cutscene
  motion player `0x560860`: `[tick] scene_jump` (no blend across a jump between two 30 Hz frames:
  the escalator steps, camera cuts), `[tick] scene_speed` (frame step `30/rate` on every switch:
  the crawl into the hole) and `[tick] scene_lock` (F7 ignored during a scene)
  (`docs/validation/10-scene-*-2026-12-01.md`); developer `[keys] quicksave` and
  `[debug] watch_file`.
- **0.4.0** (owner-verified, the first world 2 dogs at 60 and 30 Hz): `[osd] rate`, the new rate in the top-right corner after F7
  (`docs/validation/11-osd-rate-2026-12-02.md`); `[tick] dog_motion`, the world 2 dog mover
  `0x48CF30` adds its per-clip-frame move `30/rate` per tick (sites `0x48CFC4`, `0x48D220`;
  `docs/validation/11-dog-motion-2026-12-02.md`); `[tick] dog_attack`, the dogs' four per-tick dice
  rolls (`0x48FE31`, `0x48DE3A`, `0x48DEA3`, `0x48DEE0`) use doubled divisors at 60 Hz
  (`docs/validation/11-dog-attack-2026-12-02.md`).
- **0.5.0** (owner-verified, hospital world with Eileen at 60 and 30 Hz): `[fixes] candle`, the
  place-candle action `0x540110` matched clip frame 28 on two ticks and read the freed hand candle
  `0x010A40B0` (`docs/validation/11-candle-2026-12-02.md`, found with `[debug] crash_log`);
  `[tick] flame`, the candle and scene flame frames step 30 times a second (`0x53FCEB`,
  `0x508399`; `docs/validation/11-flame-2026-12-02.md`); developer `[osd] quicksave` and
  `[dev] quicksave_label` (`docs/validation/11-quicksave-osd-2026-12-02.md`).
- **0.5.1** (owner-verified): `[tick] ghost_attack`, the world 2 ghosts' six per-tick rolls
  `0x4215D0() < p` scaled by rate/30 (`docs/validation/11-ghost-attack-2026-12-02.md`);
  `[tick] voice_sync`, the apartment radio's subtitles follow the voice position `0x40D390`
  (ticks × 100/30) scaled by 30/rate (`CALL` at `0x40BB9A`;
  `docs/validation/11-voice-sync-2026-12-02.md`); the developer quick save lends the writer a work
  buffer when `0x0107CD68` is NULL.
- **0.5.2** (owner-verified unless noted): `[tick] wall_attack`, the world 2 wall enemies' three
  per-tick rolls while hidden (`0x49D270`) through the ghosts' wrapper
  (`docs/validation/11-wall-attack-2026-12-02.md`); `[tick] flame` also holds the flame step
  `0x5461D0` at its entry (`JMP` at `0x5461D0`), which covers candles that are entities of their
  own, and `[tick] scene_lock` lets F7 through during a looping ambient scene
  (`docs/validation/11-flame-entity-2026-12-02.md`); `[tick] scene_jump` also guards the int16
  rotation channel type 13 (`0x56067C`, scene version >= 1; from an audit, not seen in game).
- **0.6.0** (owner-verified): `[tick] eileen`, her decisions, waits, regeneration and condition
  (update `0x44ADE0`) run on 30 ticks a second while she walks and draws on all
  (`docs/validation/11-eileen-2026-12-04.md`); `[tick] giant_head`, the eyes `0x4E2EB0`
  (`docs/validation/11-giant-head-2026-12-03.md`); `[tick] slug`, the world 6 slugs `0x48BD30`
  (`docs/validation/11-slug-2026-12-03.md`); `[tick] spring`, the sway spring `0x4216D0` with 25 callers
  (`docs/validation/11-spring-2026-12-02.md`); `[fixes] load_memory`, the stock leak of 333 KB per load
  in `0x414A00` (`docs/validation/11-load-memory-2026-12-03.md`); developer `[dev] quicksave_menu` and
  `quickload` (F5 and F9 in the owner's ini); the tick hunt tools (`docs/architecture/TICK-HUNT.md`).
- **0.7.0**: `dialogue` is left to `eileen` when both are on (Eileen's blood texts in world 3 ran at half speed at 60 Hz, a 0.6.0
  regression; owner-verified, `docs/validation/11-eileen-voice-2026-12-04.md`). Eleven new `[tick]` keys, on in the shipped ini but
  **not owner-verified** (the owner's decision, see Rules): `enemy_rolls`, `crawler`, `haunting`, `street_spawn`, `wanderer`,
  `objects`, `effects`, `crossfade`, `rumble`, `approach`, `eileen_pose`
  (`11-enemy-rolls-2026-12-04.md`, `11-haunting-2026-12-04.md`, `11-coverage-2026-12-04.md`).
- **0.8.0**: the water prison wheel and the torch's flame (owner-verified, `12-water-wheel-2026-12-05.md`, `12-torch-2026-12-05.md`),
  and a second round through the code (69 sites, `12-second-round-2026-12-05.md`; owner runs show the chest look-at, the haunting age and
  Andrew DeSalvo's ghost's attack rate the same at 60 and 30 Hz, the rest **not owner-verified**): new keys `walkers` (Eileen's walk in
  the last fight `0x44B110`, the world 2 follower `0x4ED000`), `grab`, `medallion`, `dogs`, `look_at`, `camera`, `henry`, `play_time`; more under
  `enemy_rolls`, `screen_fade`, `effects`, `objects` and `hp_bar`. Developer quick load while Henry dies, after the death, at the title and in
  the load list (owner-verified, `12-quickload-death-2026-12-05.md`).
- **0.8.1** (owner-verified): `[tick] walkers` no longer crashes the start of the last fight at 60 Hz (Eileen's first tick was held;
  `12-finale-crash-2026-12-05.md`); the last fight played at 60 and 30 Hz with her walk at the same timing (`12-last-fight-2026-12-05.md`);
  Walter's per-tick stop roll `0x4A250B` under `enemy_rolls`.
- **0.8.2** (owner-verified): `[tick] rumble` also patches the free-play tick list entry `0x62BC90`, the path that plays every
  vibration in the game (the two calls it patched before were never reached in free play); the mod changes nothing on an unsupported
  exe; developer `[debug] site_hits` (`13-key-evidence-2026-12-05.md`, `13-build-check-2026-12-05.md`).
- **Interpolation prototype** (item 07, `[interp]`, off): D3D8 record/replay with a VS-constant
  blend. Superseded by strategy A for the release; kept for research
  (`docs/architecture/INTERPOLATION.md`).

Open (`docs/re/TICK-RATE.md` §5.1, `docs/re/OPEN-QUESTIONS.md`): the owner's test of the keys new in 0.7.0 and 0.8.0, the window-look
schedule (Q23; the knock jolt is fixed by `[tick] knock`), the fade at the end of a video (`0x412CA0`, step `(30/fps)/36` per pass; the videos themselves run outside the tick), route time delta (Q17), the dogs' state 19 jitter, OTSMod's own camera. Gamepad behaviour after the mouse changes is untested.

## Environment

| What | Where |
|---|---|
| Game folder | `<game>` — the path in `config.local.toml` (`[game].dir`) |
| Target exe | `<game>\SILENT HILL 4.exe`, 2 793 472 bytes, sha256 `1f846769…6833` |
| Installed mod stack | Stock: `d3d8.dll` is sh4modloader's "SH4Framework" proxy, `ori_d3d8.dll` is GOG's wrapper, plugins live in `plugins\`. After `tools\install.ps1` ours is `d3d8.dll` and the framework is `d3d8_upstream.dll` — see `docs/re/INSTALLED-STACK.md` |
| MSVC x86 | `C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars32.bat` |
| Python | 3.13 on PATH (`python -I tools\verify-sites.py`) |
| Ghidra | project `test`, program `/SH4/SILENT HILL 4.exe`, MCP tools + HTTP bridge `http://127.0.0.1:8089` |

The game is 32-bit. Always `vcvars32.bat`; a 64-bit build cannot be loaded into it.

## Verified facts (build 1.0.0.1; re-verify with `tools/verify-sites.py` before contradicting)

The exe is a PE32 with a **fixed image base `0x00400000`**, no ASLR, no NXCOMPAT. VA = `0x400000` + RVA.
Offsets below are virtual addresses in that build.

* **The clock.** `FUN_00414a50` (`0x414A50`) is the main loop. It computes
  `period = QueryPerformanceFrequency / 30` once (`PUSH 0x1E` at `0x414EFA`, `__alldiv` at
  `0x576B10`) and stores it in `0x610DDC`. Each iteration compares a 64-bit deadline
  (`0xECB330`/`0xECB334`) with QPC (`0x13DC390`/`0x13DC394`, frequency `0x13DC398`; `timeGetTime`
  fallback with flag `0xECB328`), runs update+render, then advances the deadline by `period`.
* **No measured delta time.** The QPC values in the loop feed the deadline only. What the game
  logic reads as "dt" is `1 / 0x5D5248`, a constant set at start-up.
* **Two extra loop knobs.** `0xECB218` makes the *next* period `2 × period` (block
  `0x4151F3`–`0x415223`); `0x610DE0` is set to 1 at the end of a rendered frame.
* **fps global.** `MOV dword ptr [0x5D5248], 0x1E` at `0x403169` inside `FUN_00402F20`.
  `FUN_0055AE50` (`0x55AE50`) returns it; `FUN_0055AE60` (`0x55AE60`) returns `1.0 / fps`.
  `FUN_0055AE60` has **≥ 260 call sites**, including the entity/gameplay module (`0x53xxxx`).
* **Hard-coded 1/30.** Float `0x3D088889` at `0x5B7E80` in `.rdata` (≈66 readers), plus one inline
  copy `MOV [ESI+0x7DC560], 0x3D088889` at `0x4116BB` in `FUN_00411600`. A third, writable
  `1/30` at `0x614FF0` is *derived* from fps by `FUN_0045E830` and needs no patch.
* **One tick = one frame.** `FUN_0042D1A0` (`0x42D1A0`) dispatches one of 8 states through the
  table at `0x611964` (entries are data; create functions in Ghidra to follow them) and increments
  the frame counter `0x013DC324` once per tick. It then calls `FUN_00553850(0)` (`0x553850`),
  which walks 300 entity slots (base `0x011B6424`, stride `0x430`) and calls each
  `update(entity)` — **with no dt argument**. Entities that need time read the global above.
* **Tick-counted logic is real.** `FUN_0053C250` gates work on `(frame & 3) == 0` and
  `(frame & 0x1F) == 0`. `FUN_00515A10` computes `sin(i * 2π / (fps * 0.033333335 * 32))`, which is
  a period of 32 at 30 fps and 64 at 60 fps. `FUN_00534590` adds `speed * 0.033333335` per tick.
* **60 Hz exposes a window-view crash.** The window-look state machine `FUN_0054F990` handles states
  0/1/2; state 3 jumps to a tail that calls `0x55C650` with the never-initialised local
  `[ESP+0xC]`. On the second look the controller (`0x011D56A0`) was still in state 3, the word held
  `0xBF800000` (`-1.0f`), and the helper faulted at `0x55C670` reading `0xBF8000E4`. The mode disable
  path (`0x54FCD0`) clears `0x010A5900` but never resets `+0x410`. This is a game bug exposed by the
  faster tick, not a patch-site failure — see Q15 and `docs/re/BINARY-MAP.md` "Window view". A stock
  control run (two window looks, `enabled=0`) did not crash and showed full-screen film grain.
* **The frame is presented through `IDirect3DDevice8` at `0x006E7D94`.** `BeginScene` is slot 34
  (`0x4150B8`/`0x4150C8`), `EndScene` 35 (`0x55ADC5`), `Present` 15 (`0x55ADDB`), `Clear` 36
  (`0x55ADE9`); the per-frame path is `FUN_0055ABF0`. Item 04 wraps `CreateDevice` (15), `Present`
  and `BeginScene` on copied vtables and forwards the rest.
* **The renderer's transform pipeline has no 4x4 in the node.** Node stride `0x70` stores local
  quat/pos (`+0x00`/`+0x10`) and world quat/pos (`+0x30`/`+0x40`); the 4x4s are materialised into a
  `0x40`-per-node palette at `drawObject+0xC0` by `0x418440` (`0x429850` allocates it). The camera
  view is at camera `+0xE0` → `0xF8D590`, projection `0xF8D510`, combined `0xF8D5D0` → render
  context `0xF4E720`/`0xF4E760`/`0xF4E7A0`; `0x427E60` folds the view into each node palette and
  `0x4287F0` uploads 3 constants per bone at `c0x22+3i` (`0x428E84`). The draw object is the entity
  slot's first `0x100` bytes (slot base `0x011B6020`, stride `0x430`; `slot+0x408`). Details:
  `docs/re/BINARY-MAP.md`, "Transform pipeline".
* **Community state.** The retail and GOG releases are capped at 30 fps in gameplay. Only two
  public attempts exist (Nemesis2000's wrapper, sh4modloader's FPS uncap); both are described as
  extremely buggy, and sh4modloader removed its framerate hacks in v1.2. See
  `docs/re/PRIOR-ART.md` for sources and dates.

## Rules

* **Never modify `<game>\SILENT HILL 4.exe` on disk.** Every patch is in memory, after an
  original-bytes check. A failed check skips that patch and logs it.
* `data/sites.json` is the single source of truth for patch sites. Code reads it (generated header
  or embedded table); it is not duplicated in C.
* Patch as late as the data allows. `0x5D5248` is overwritten during graphics init, so patch the
  immediate at `0x403169` (or write the global after init), not from `DllMain`.
* New behaviour is **off by default in code**: a missing ini key is off. One ini key per knob, so
  an A/B run changes exactly one thing. The shipped `dist-files/sh4_60fps.ini` turns on only what
  the owner has verified in game; a new fix joins it after that. Until 1.0.0 the owner may ship fixes
  that are not fully tested (decided 2026-12-04 for 0.7.0); the ini, README and release notes then say so.
* The release runs the simulation at 60 Hz (strategy A). Each change keeps the stock 30 Hz
  behaviour reachable (F7, or the key off) and must keep gameplay timing at its 30 Hz values.
* A community claim is a lead, not a fact: give it a URL and a date in `docs/re/PRIOR-ART.md`, and
  prove the address yourself before it enters `data/sites.json`.
* `ori_d3d8.dll` is loaded by name by the `d3d8.dll` framework. Never rename, replace or delete it.
* Evidence goes to `docs/validation/<topic>-<YYYY-MM-DD>.md` with the command, the log excerpt and
  what is still unexplained. Raw captures stay in `local/`.
* Subagents report; they do not commit.
* `docs/plans/` and `docs/local/` are personal notes and stay out of git. What others can use
  goes to `docs/re/`, `docs/architecture/` or `docs/validation/`.
* A release follows `docs/conventions.md`, "Versions and releases".

## Commands

```powershell
python tools\verify-sites.py                  # 365/365 sites ok on the installed build
python tools\verify-sites.py --search         # locate the same sites by signature
python tools\verify-sites.py --json           # machine-readable, for scripts

powershell -ExecutionPolicy Bypass -File tools\check-repo.ps1
powershell -ExecutionPolicy Bypass -File tools\sync-agent-skills.ps1 -Check
```

Build and install:

```powershell
cmd /c build.bat                              # -> build\sh4_60fps.dll (static CRT, 32-bit)
cmd /c build.bat probe                        # -> the throwaway Q13 plugin probe
powershell -ExecutionPolicy Bypass -File tools\install.ps1
powershell -ExecutionPolicy Bypass -File tools\uninstall.ps1
python tools\capture-debug-output.py          # OutputDebugString sink for a game run
python tools\analyze-telemetry.py             # CSV distributions and tick deltas
python -I tools\tickhunt\record.py            # observe a play session (F11 = mark) -> local\hunt\<session>
python -I tools\tickhunt\report.py local\hunt\<session>   # -> report.md with per-tick candidates
python -I tools\tickhunt\idioms.py           # static list of unpatched per-tick code -> local\idioms.json
powershell -ExecutionPolicy Bypass -File tools\package-release.ps1   # -> dist\sh4-60fps-<version>.zip
```

## Ghidra recipe

The analysis that produced `data/sites.json` used the MCP tools on program
`/SH4/SILENT HILL 4.exe`:

1. `list_open_programs` / `get_metadata` — confirm build, image base, function count (7 741).
2. `list_imports` — `QueryPerformanceCounter`, `timeGetTime`, `Sleep`, `Direct3DCreate8` first.
3. `get_xrefs_to EXTERNAL:…` on those imports, then `decompile_function` on each caller.
4. For a candidate global: `get_xrefs_to <VA>` to separate writers from readers, then decompile
   one reader to see the arithmetic.
5. `disassemble_bytes` around an immediate when the decompiler hides the argument (it displays
   `__alldiv()` with no arguments; the pushes on the stack are the truth).
6. `search_byte_patterns` for a float (`8988083D` = `0x3D088889`) when you need every literal copy.
7. Verify the result against the file, not the decompiler: `python tools\verify-sites.py --search`.

Pitfalls seen here: Ghidra labels the helper at `0x576B10` `__alldiv` but shows no arguments; a
float constant in `.rdata` can have dozens of readers and still be one patch site; entity update
callbacks are function pointers stored in a data array, so xrefs to the *updater* do not show the
callbacks.

## Specialist passes

Project skills live in `.agents/skills/` (read by Codex, DSH and other harnesses) and as identical
copies in `.claude/skills/` (read by Claude Code). Load the one that matches the work before
starting it; when delegating, name the skill in the subagent's prompt. Each skill ends with a
ready delegation prompt.

| Skill | Load it when |
| --- | --- |
| `sh4-re` | finding or proving something inside `SILENT HILL 4.exe`: a function, a global, a vtable slot, a struct offset, a patch site |
| `sh4-research` | checking prior art or community claims, comparing builds, or deciding what to measure next |
| `sh4-runtime-test` | installing a build, handing a checklist to the human, reading a log, turning an observation into evidence |
| `sh4-review` | a change looks finished, before commit or before a test build goes to the human |
| `sh4-skill-set` | deciding where new knowledge goes, or changing these skills and agents |

Claude Code also has subagents in `.claude/agents/` that preload those skills: `sh4-re-analyst`
(read-only RE), `sh4-researcher` (read-only sources and build comparison) and `sh4-reviewer`.
They are read when a session starts.

- Edit skills in `.agents/skills/` only, then run `tools\sync-agent-skills.ps1` (`-Check` reports
  drift and exits 1).
- A skill routes and reminds; facts belong in `docs/` and rules in this file.

## Conventions

See `docs/conventions.md`: Conventional Commits, one plan item = one commit, English in the repo,
Norwegian in chat with the owner.
