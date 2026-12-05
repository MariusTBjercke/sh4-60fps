# Validation evidence

One file per test topic: `docs/validation/<topic>-<YYYY-MM-DD>.md`. The point is that a later
session can tell what was actually observed, on which build, and what remains unexplained.

Builds named 0.2.0–0.9.33 below are unreleased development builds from before the first public
release, 0.1.0, which contains all of them.

## Template

```markdown
# <topic> — <date>

Build: DLL <version> (`build\sh4_60fps.dll`, sha256 <hash>), exe sha256 <hash>
Config: <the ini section that differs from default, or "stock">
Baseline: `docs/validation/<baseline file>` or "first run, see below"

## What was run
<command, or the human route: save name, corridor, actions>

## Result
<the numbers table, or the log excerpt in a fenced block>

## Interpretation
<what it shows; what it does not show>

## Still open
<the question this run did not answer, with a pointer to OPEN-QUESTIONS.md>
```

## Rules

* Numbers, not adjectives. If the claim is "smoother", the file needs the present-interval
  distribution or the tick/frame ratio that backs it.
* Quote the log verbatim for anything surprising; paraphrase loses the detail that matters.
* State what the run does **not** prove. A clean run of one corridor says nothing about the boss.
* Name the plan item this evidence closes (the plan itself is kept locally).

## Index

| File | Topic | Item |
|---|---|---|
| `02-dll-skeleton-2026-11-25.md` | Proxy loads, chains to SH4Framework, verifies 4/4, plugin ABI probe | 02 |
| `03-time-base-knobs-2026-11-25.md` | Five knob combinations; period_us 16666 / dt 0.016667 at 60 Hz; owner run and window-view crash | 03 |
| `04-telemetry-2026-11-25.md` | Per-frame CSV, MARK, chunked flushes; stock vs 60 Hz present timing | 04 |
| `first-ab-2026-11-25.md` | First measured route: stock 14.500 s vs 60 Hz tick 12.733 s; film grain at 60 Hz | 05 |
| `07-camera-interpolation-2026-11-28.md` | Camera prototype: split works, extra frames are black, blend source unstable; keep-frame site insufficient | 07 |
| `07-d3d8-census-2026-11-28.md` | D3D8 call census: 67 draws/frame, no dynamic resources, no locks after use, ≤ 226 KB UP data; record/replay feasible | 07 |
| `07-replay-v0-2026-11-28.md` | Replay v0: smoke test (870/872 replayed) and the owner's gameplay run (3712/3714 replayed, 16.667 ms, no flicker, F1 works, 4 failed calls) | 07 |
| `09-stance-2026-11-30.md` | Weapon-ready walk at 60 Hz: p[0] is a per-tick step, seven thresholds and the 9.1 step scaled (`[tick] move`); grab release frame; owner: the same at 60 and 30 Hz | 09 |
| `10-report-key-2026-12-01.md` | Bug report key (`[keys] report`): world/scene, player values and tick timing over the last 60 s; owner run through a door shows the scene change | 10 |
| `10-knock-2026-12-01.md` | Window-knock jolt held rate/30 ticks (`[tick] knock`, `0x54C6AD`, `0x54C705`); owner: the same shake at 60 and 30 Hz | 10 |
| `10-look-lock-2026-12-01.md` | Skewed walk after the chest: the 1:1 mouse turned the body during a camera look-at; now silent while `0x010834C0` is 1 or the look input is locked; owner: control taken at once, as stock | 10 |
| `11-osd-rate-2026-12-02.md` | On-screen rate message (`[osd] rate`) after F7, drawn in the `Present` hook; wrong device slots fixed; owner: works, top right | 11 |
| `11-dog-motion-2026-12-02.md` | World 2 dogs moved 2× at 60 Hz: the mover `0x48CF30` adds a clip-frame move per tick; `[tick] dog_motion` scales it by 30/rate; owner: the same at 60 and 30 Hz; slow movement (state 19) still 2× | 11 |
| `11-dog-attack-2026-12-02.md` | Dogs' per-tick dice rolls (attack 1/30, evade 1/10/15/45) doubled at 60 Hz (`[tick] dog_attack`); attacks from state 19: 0.86 vs 0.50/s before, 0.62 vs 0.68/s after; state 19 movement is jitter, not patched | 11 |
| `11-candle-2026-12-02.md` | Holy Candle crash at 60 Hz: the place action matched clip frame 28 on two ticks and read the freed hand candle (`[debug] crash_log`); `[fixes] candle`; owner: placed at 60 and 30 Hz | 11 |
| `11-flame-2026-12-02.md` | Candle flame and glow stepped once per tick (`0x545A50`, `0x5461D0`); `[tick] flame` steps 30 times a second; owner: the same speed at 60 and 30 Hz | 11 |
| `11-quicksave-osd-2026-12-02.md` | Developer quick save: on-screen message and "Quick save HH:MM" list label in the place names' font; owner: works, same size | 11 |
| `11-ghost-attack-2026-12-02.md` | World 2 ghosts: movement and the 5 s life drain already in seconds; six per-tick rolls (`0x4215D0 < p`) 2× at 60 Hz, scaled by `[tick] ghost_attack`; owner: no clear difference at 60 and 30 Hz | 11 |
| `11-flame-entity-2026-12-02.md` | Candles as entities (callback `0x5461D0`) at the rock, world 3: entry `JMP` to the flame hold; looping ambient scene no longer blocks F7 | 11 |
| `11-quickload-2026-12-03.md` | `[dev] quickload`: F9 opens the save screen as a load list (Esc back, empty slot buzzes), the pick loads through the title in ~5 s; Shift+F9 loads the slot written last; at 60 and 30 Hz | 11 |
| `11-load-memory-2026-12-03.md` | Stock leak: 333 KB of the game heap per quit and load (`0x414A00` allocates the model pools again); `[fixes] load_memory` uses the retired pools again; heap after the quit 3608 KB at every one of 11 quits, in play 22 299 KB after all 8 direct loads of the same place | 11 |
| `11-quickload-direct-2026-12-03.md` | `[dev] quickload = 2`: the load skips the title; nine loads in worlds 1 and 6, 1.94–1.99 s from key to play, world change, menus and F7 fine afterwards; 333 KB heap per load, as a load from the title | 11 |
| `11-quicksave-menu-2026-12-03.md` | `[dev] quicksave_menu`: the quick save key opens the red notebook's save screen anywhere; five opens in worlds 1 and 6, saves load; Shift + key still writes slot 30 | 11 |
| `11-coverage-2026-12-04.md` | Objects, effects, clip crossfade, vibration, Henry's approach, Eileen's head and feet: eight `[tick]` keys built from reading the code, **not tested in game** | 11 |
| `11-haunting-2026-12-04.md` | Room 302 hauntings age per tick (60.0 per second seen at 60 Hz), so they fade in half the time; the windows `0x54AC50` rattle in steps of 133 / 267 ms at 60 / 30 Hz; `[tick] haunting` built, **effect not measured yet** | 11 |
| `11-enemy-rolls-2026-12-04.md` | `[tick] enemy_rolls` (23 per-tick rolls of other enemies) and `[tick] crawler` (enemy `0x476170`: roll, turn, tail): built and read in the disassembly, **not tested in game** | 11 |
| `12-torch-2026-12-05.md` | Forest world torch: 180 s with oil, 30 s without, counted in seconds; 179.98 s measured across both rates. Its flame trailed half as far at 60 Hz; fixed under `[tick] effects`; owner: looks right | 12 |
| `12-water-wheel-2026-12-05.md` | Water prison, the wheel at the bottom (`0x4EAC70`): 1.99° per tick, 119 / 60 °/s at 60 / 30 Hz; 59.7 °/s at both after the fix under `[tick] objects`; owner: looks right | 12 |
| `12-second-round-2026-12-05.md` | Second round through the code with four subagents: 69 sites, eight new keys (`walkers`, `grab`, `medallion`, `dogs`, `look_at`, `camera`, `henry`, `play_time`); Eileen's walk in the last fight and the world 2 follower ran 2× at 60 Hz; read from the code; first run in game: stable, chest look-at, haunting age and wheel the same at 60 and 30 Hz; the movie before Andrew's ghost changes pace in the file itself; second run: Andrew's ghost attacks 5.0 and 4.8 times a minute at 60 and 30 Hz | 12 |
| `12-final-fight-2026-12-05.md` | The last fight read from the code: Walter (enemy type 16) twice, the rotating parts, Eileen; Walter's timers per second, one per-tick roll fixed (`0x4A250B`); not tested in game | 12 |
| `12-last-fight-2026-12-05.md` | The last fight at 60 and 30 Hz: no crash in five starts, Eileen's walk cycle equal (7.07 s + 1.17 s), the ending decided by how long the fight took | 12 |
| `12-finale-crash-2026-12-05.md` | Crash at the start of the last fight: `[tick] walkers` held Eileen's first tick there, so her clip was NULL in `0x43E670`; fixed | 12 |
| `12-cutscene-length-2026-12-05.md` | A room 302 cutscene is as long at 60 Hz as at 30 Hz; the log's 0.6 s difference is the scene detector's 30-tick tail | 12 |
| `12-ghost-orbit-2026-12-05.md` | Andrew's ghost circled for 64 s: the fly-to-point state never arrives when the point is out of reach in height; speed and turn are per second, so not a 60 Hz bug; no change | 12 |
| `12-quickload-death-2026-12-05.md` | Developer quick load while Henry dies, after his death, at the title and in the load list; the death sequence from the owner's run; owner-tested: dying, title and load list work | 12 |
| `11-eileen-voice-2026-12-04.md` | Eileen's blood texts in world 3 ran at half speed at 60 Hz: `[tick] dialogue` and `[tick] eileen` corrected the same counter (0.6.0 regression); 24.3 s for a 12.3 s text; after the fix 18.68 s for 18.67 s, also with F7 during the text; owner: the text follows the voice | 11 |
| `11-eileen-2026-12-04.md` | Eileen (`0x44ADE0`) decides, walks, waits and recovers per tick: state switches 2.35 / 1.16 per second, 524 / 332 units per second while walking at 60 / 30 Hz; after `[tick] eileen`: top speed 570 / 570, regeneration 0.0745 / 0.0749 per second; owner: looks the same | 11 |
| `11-giant-head-2026-12-03.md` | Hospital, the giant head's eyes: a new random shake every tick (`0x4E2EB0`), 9.02 / 4.56 rad/s at 60 / 30 Hz; 4.46 / 4.57 after `[tick] giant_head`; owner: looks the same | 11 |
| `11-slug-2026-12-03.md` | Apartment world slugs: pause roll, tail and turn per tick; pauses 0.173 / 0.084 per second at 60 / 30 Hz before, 0.095 / 0.102 after `[tick] slug` | 11 |
| `11-spring-2026-12-02.md` | World 4 peephole creatures: the sway spring `0x4216D0` stepped per tick, 2× at 60 Hz; `[tick] spring` sets its parameters per step; 2.13 / 2.06 zero crossings per second at 60 / 30 Hz after the fix | 11 |
| `11-wall-attack-2026-12-02.md` | Escalator wall enemies: three per-tick rolls while hidden (`0x49D270`), 2× at 60 Hz; `[tick] wall_attack` scales them; hidden time 1.70 / 1.63 s at 60 / 30 Hz after the fix | 11 |
| `11-voice-sync-2026-12-02.md` | Apartment radio: subtitles synced to a voice position counted in ticks/30 (`0x40D390`), 2× at 60 Hz; `[tick] voice_sync` scales it; bisect, trace and owner: right pace | 11 |
| `13-key-evidence-2026-12-05.md` | The 0.7.0 and 0.8.0 keys: the functions their 207 sites live in, their owners, and the entity-seconds at 60 / 30 Hz in the 25 recordings; which keys are shown, have data at both rates, ran at 60 only, never ran, or need `[debug] site_hits` | 13 |
| `13-build-check-2026-12-05.md` | Unsupported exe: the ini is ignored and no site is read or written; a 32-bit test host loads and unloads the DLL cleanly (before: load failed, the `[interp]` flag write at attach) | 13 |
| `07-replay-v1-2026-11-28.md` | Replay v1 (VS constant blend, F9 toggle): owner's gameplay run, "an obvious difference"; 96.8 % of gameplay frames blended, 99.2 % of constant blocks matched, 16.667 ms pacing; second run: `CopyRects` failures all match live ones; shadow streaks caused by redrawing offscreen targets in the replay, fixed in 0.8.4; 0.8.5 redraw modes; 0.8.6 owner run: the full-screen redraw streaks, the small one does not (0.8.7 default) | 07 |
