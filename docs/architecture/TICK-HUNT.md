# Tick hunt: finding per-tick behaviour from a normal play session

Status: phases 1, 2, 3 and 6 built (2026-12-03); phases 4 and 5 planned.

## Why

Every fix since 0.2.1 started the same way: the owner noticed that something looked fast at
60 Hz, an observer script (`entlog.py`, `dogchase.py`, `springlog.py`) logged that one enemy per
tick, the owner switched with F7, and the per-second rates were compared by hand. That works, but
it stops play for each enemy, and it only finds what someone already noticed.

The tick hunt does the comparison for everything at once. The owner plays a normal session and
presses F7 now and then near enemies, so the same kind of entity is seen at both rates. Afterwards
the report lists every entity type whose behaviour per **second** differs between 60 and 30 Hz.

The principle is the same one used by hand: a behaviour counted in game time has the same rate per
second at 60 and 30 Hz; a behaviour counted per tick has twice the rate at 60 Hz.

## Use

The owner's routine: double-click **`SH4 tick hunt`** in the game folder (a shortcut to
`tools\tickhunt\hunt.bat`), then start the game. A console window shows the time spent at each
rate in the current scene every 15 s. When the game exits the recorder writes the report itself
and the window stays open until a key is pressed.

```powershell
tools\tickhunt\hunt.bat                       # what the shortcut runs: record.py --report
python -I tools\tickhunt\record.py            # the same without the report; waits for the game
python -I tools\tickhunt\report.py local\hunt\<session>   # (re)write report.md for a session
```

The shortcut is not part of the install; recreate it with PowerShell (`WScript.Shell`
`CreateShortcut`) pointing at `hunt.bat` with the repository as the working folder. A window
closed during play loses at most the last 2 s of events; the report reads what is there.

- The recorder only reads game memory. It never writes to the game and never sends keys.
- **F11** (the DLL's telemetry `mark` key, harmless when telemetry is off) drops a marker:
  "something looked wrong here". The recorder beeps once. Option `--mark-key`.
- Output: `local/hunt/<yyyy-mm-dd>_<hhmmss>/` with `events.bin.gz` (per tick, per live slot),
  `fields.npz` (per-offset change statistics), `marks.json`, `states.jsonl` (the game state
  stack `0x01236D48`/`0x01236D4C` and the menu words, on each change), `hauntings.jsonl` (room 302's
  hauntings, once a second in world 1; the report turns it into age per second), `meta.json` and a copy of the
  installed `sh4_60fps.ini`. Eileen keeps her position elsewhere in the slot; `TRACK` in `common.py`
  lists such entities. `report.py` writes `report.md` next to them.
- `report.py --entlog <csv>` reads an older `entlog.py` capture instead of a session.

What the owner does: play as normal; near something new (an enemy, a moving object), stay at
least half a minute at 60 Hz, press F7, half a minute at 30 Hz. Random behaviour (attack rolls)
needs more time than continuous behaviour (speed, turning).

## Phases

| # | What | State |
|---|---|---|
| 1 | Recorder: per-tick event stream of every entity slot and the player, per-offset field statistics per entity type and rate, mark key, ini snapshot | built |
| 2 | Report: per entity type and scene, the per-second rates at 60 and 30 Hz (state switches, transitions, speed, turning) and the fields that change twice as fast; marks with what was alive; known fixes named | built, checked on the slug captures |
| 3 | Static idiom index: every unpatched per-tick idiom in `.text` (`0x4215D0()` rolls, the spring `0x4216D0`, small `.rdata` steps added to fields, frame-counter masks, `1/30` reads), per function, minus the sites in `data/sites.json` | built (`tools/tickhunt/idioms.py`); findings in `docs/re/TICK-IDIOMS.md` |
| 4 | Coverage: the recorder samples the main thread (opt-in) and maps it to functions; the report lists what ran per scene and what ran only around a mark, and joins it with phase 3 | planned, next |
| 5 | DLL `[dev] auto_rate = <seconds>`: switches 60 ↔ 30 by itself outside scenes, through the F7 path, so the A/B needs no key presses | planned |
| 6 | F5 opens the game's own save screen anywhere (pick any slot), with a DLL slot picker as the fallback | built (`[dev] quicksave_menu`), awaiting the owner's test |

### What each phase catches

- Phases 1–2 see entities: anything with a slot in the 300-slot table (`0x011B6020`, stride
  `0x430`), whose first `0x400` bytes hold the draw object and the bump-allocated work, plus the
  player struct `0x010A0F20`. They do not see particles, texture scrolls, lights or the camera,
  and they need time at both rates in the same scene.
- Phase 3 needs no play at all; it is the list of everything that *could* be per tick.
- Phase 4 narrows phase 3 down to what actually ran where the owner was, including code that is
  not an entity (effects, camera, scene scripts).
- Phase 5 removes the only manual step from phases 1–2.

### Phase 3: the static list

```powershell
python -I tools\tickhunt\idioms.py                        # scan -> local\idioms.json, counts per kind
python -I tools\tickhunt\idioms.py --list 4b2c00-4b8800   # the hits of the functions in a range
```

It disassembles the exe with `dumpbin` (the Visual Studio in `config.local.toml`), so it needs neither
the game nor Ghidra. Each function is run once with symbolic registers and a symbolic x87 stack. It
records a float or integer in memory that is stored back as a function of itself, a random number
that is compared (`roll`) or used as a value (`rand`, e.g. a shake), the tick counter masked, a clip frame tested for equality, and a blend helper called
with a constant factor. A float update that contains `1/fps`, `fps` or the enemy dt is class `dt` and
not listed. A hit with a patch site at the instruction, in the 12 before it or at the function's entry
counts as patched.

- The scan itself cannot tell a roll made every tick from one made when a state starts. That is read
  by hand; what has been read is in `docs/re/TICK-IDIOMS.md`.
- It does not follow values through helper functions, so a step inside a callee (the slug turn
  `0x421B30`) is missed or shows only as class `field`. Eileen's movement is an example: the position
  goes through a getter and a setter, and was found by reading the functions around her listed hits.
- Checked against the fixes already made: all 14 dice-roll sites, the particle gates, the turn steps,
  the decay factors and the slug ramp are found and marked patched. Not found: thresholds and gains
  applied to input, calls whose length is in clip frames, and the HP bar's and eye icon's `sin(counter)`
  steps (their counters are listed as `int`).

### Phase 4 plan: coverage by sampling

- `record.py --coverage [hz]` (default 250 samples/s; the bat turns it on once its cost is
  measured). Python is 64-bit and the game 32-bit, so a sample is `OpenThread` on the game's main
  thread (the one that runs `0x414A50`; pick it once as the thread whose `Wow64GetThreadContext`
  EIP lands in the exe most often), then `Wow64SuspendThread`, `Wow64GetThreadContext`,
  `ResumeThread`. Suspended for microseconds; read-only in effect.
- Per sample: EIP, plus a heuristic call stack: the first 64 dwords above ESP that point just
  after a `CALL` in `.text` (checked against the exe bytes). This attributes shared helpers (the
  roll `0x4215D0`, the spring `0x4216D0`) to the function that called them.
- Functions: a one-time export of the function starts from Ghidra (7 741 functions) to
  `tools/tickhunt/functions.json`; addresses map by binary search. Fallback without the export:
  bucket by 256 bytes.
- Stored per (world, scene, rate, in-scene flag): sample counts per function, as leaf and as
  caller, in `coverage.npz`. Around each mark (±5 s) a separate histogram.
- Report: per scene, the functions that ran and are not yet in `data/sites.json` (patched
  functions named); "only around this mark" (ran within ±5 s of a mark and rarely elsewhere in
  the scene); after phase 3, the rows with unpatched per-tick idioms first.
- Check: the slugs again. The roll site `0x489A6E` is inside `0x489960`, which should show up as
  a caller of `0x4215D0` in world 6 scene 5; with `[tick] slug` on, the CALL goes to the DLL
  wrapper instead.
- Risk: suspending the thread costs time. Measure missed ticks and the tick period
  (`[telemetry]` or the recorder's own tick timing) at 0, 250 and 1000 Hz before the bat turns it
  on.

### Phase 6 plan: F5 opens the save screen

What the game does (Ghidra and `states.jsonl` of hunt session `2026-12-03_193029`, in which the
owner saved at the red notebook in world 1 scene 1, once with a save and twice without):

- The notebook does **not** use top-level game state 4. State 4 (handler `0x42CF10`, table
  `0x611964` entry 4) is the load screen from the title; the stack showed `[4, 2, …]` only while
  loading at the start of the session.
- The notebook is an event handler `0x4CCFE0(obj)` with its state at `obj+0x410`. State 0: set
  state 1, `CALL 0x4141A0`, `CALL 0x4D0C60` (opens the in-game menu in mode 1:
  `0x4F8DD0` sets `0x0107BF54 = -1`, request `0x0107BF58 = 1`, callback `0x0107BF5C = 0`), then
  `0x4D0C80(0x4CCDC0)` stores the save callback in `0x0107BF5C`. State 1: waits for the done flag
  `0x00FD1577`, then `0x00FD1570 = 0`, `CALL 0x4141B0`, returns 1.
- In the log: menu word `0x0107BF54` goes -1 → 0 (request 1) → 1 and stays 1 for the whole save
  screen (20 s with the save, 16 s and 7 s without), then 8 → 0.
- The callback `0x4CCDC0` steps through `0x00FD1575`: fade in, the save screen init `0x571AC0`
  (or `0x571B10` when `0x00FD5BB8` != 0), the screen `0x570760` until it returns non-zero, fade
  out, then `0x4F8E60` closes the menu and sets `0x00FD1577 = 1`. Its fade level `0x00FD1570`
  moves **6.4 per tick** (128 in 20 ticks). It runs while the in-game menu word is 1, and
  `[tick] menus` holds the stock 30 Hz while a menu is open, so it should take 0.67 s at both
  rates; check by eye.
- `0x4CCD70` (around `0x4CCD76`/`0x4CCD7D`/`0x4CCD94`) clears `0x00FD1574`/`0x00FD1577` and stores
  an allocation in `0x00FD1578`: the notebook object's setup, still to be read.

Steps:

1. RE: read `0x4CCD70` (what `0x00FD1578` holds; whether the callback needs it), `0x4141A0` /
   `0x4141B0` (called around the screen, also by state 4), and where `0x00FD1575` is reset to 0.
2. DLL: F5 with `[dev] quicksave = menu` (default stays slot 30), in free play only (state 6,
   menu 0, request 0, no scene, no fade): do what state 0 of `0x4CCFE0` does, at the start of a
   tick, then watch `0x00FD1577` and do what state 1 does. The place label in the slot list comes
   from the place id `0x4D03C0()`, as for the quick save, so a save made away from the notebook
   shows where it was made.
3. Test: save at three places outside the apartment, load each; open and cancel; F7 before and
   after; the notebook itself still works.
4. Fallback if the screen cannot be opened safely away from the notebook: a DLL slot picker on
   the OSD (place and play time from the card directory `0x0107C1A0`; arrows, Enter, Esc) that
   writes through the existing quick save path `0x56F370`.
5. If the notebook fade looks fast at 60 Hz after all: a separate key for `0x00FD1570 ± 6.4`.

State (2026-12-03): steps 1–2 built as `[dev] quicksave_menu` (`src/quicksave.c`; DLL.md,
"Quick save"); installed for the owner's test, not yet tried in game.

Either way the default stays as today (slot 30, no menu) until the owner has tried it.

## How the report decides

For each entity type (update callback `slot+0x404`), world and scene, at each rate:

- **Entity-seconds**: live slots × ticks / fps, counted only while playing (no in-game menu,
  game state 6). Cutscene ticks are kept apart.
- **State switches**: changes of each slot word `+0x408`…`+0x42C` per entity-second (the state
  is the int16 at `+0x410`, the sub-state the int16 at `+0x412`), and the most common
  transitions `a → b` per entity-second.
- **Speed and turning**: distance and rotation angle of the draw object (`+0x10` position,
  `+0x00` quaternion) per entity-second.
- **Fields**: for every dword of the slot, how often it changes and the sum of `|Δ|` as a float,
  per second. Many fields are pointers or depend on what the player does, so this table is
  noisy; it is the place to look once a behaviour row is flagged.

Ratio = rate at 60 / rate at 30. A row is flagged when the ratio is near 2 and the counts make
it unlikely to be chance (`z` of the log ratio, Poisson counts). Ratio near 1 is fine. Speed and
turning have no event count, so they are flagged by ratio and time alone.

## Checked against earlier captures (2026-12-03)

`report.py --entlog` on the `entlog.py` captures behind two fixes, without being told what to
look for:

| Capture | Build | What the report flagged |
|---|---|---|
| `slugs-2026-12-03.csv` | no `[tick] slug` | slug `0x48BD30` sub-state switches 0.171 / 0.084 per s, ratio **2.02** (z1 3.9); crawl → pause 1.94, pause → crawl 2.06. Same numbers as the hand analysis in `docs/validation/11-slug-2026-12-03.md` |
| `slugs-fix-2026-12-03.csv` | roll, ramp, tail fixed; turn not | slug rows fine; the no-op parts `0x401000` (the slug bodies) move **1.79** × as far per second: the turn the owner saw by eye |
| `slugs-fix2-2026-12-03.csv` | all five slug sites | nothing (switches 0.92, parts distance 0.98) |
| `wallmen-2026-12-02.csv` | no `[tick] wall_attack` | wall enemy `0x49D0C0` state switches ratio **2.28** (z1 2.9) |
| `wallmen2-2026-12-02.csv` | `[tick] wall_attack` | nothing |

The `wallmen` capture also flags state 4 sub-state switches at 0.30–0.36 (fewer at 60 Hz, 7–9
events); with that few events it is likely what the player did. A synthetic `fields.npz` checks
the field table: a `+0.05` per tick float and a `+1` counter are listed, a `1.5/fps` step and
random words are not. The live recorder has not yet run against the game.

## Known limits

- The recorder polls; a missed tick only shortens the sample (differences are taken only between
  consecutive ticks).
- The behaviour of an enemy depends on what the player does. Rates compare well when the owner
  does the same thing at both rates; a flagged row is a candidate, not a proof.
- Slot reuse: a slot whose callback changes between ticks starts a new sample.
