# What is known about each key added in 0.7.0 and 0.8.0, 2026-12-05

Build 1.0.0.1 (`1f846769…6833`), sites of `33de580`. Work package 2 of the 1.0.0 plan: for every key that is on in the shipped
ini but has not been compared in game as a whole, where its sites live, whether that code ran in the 25 tick hunt recordings
(2026-12-03 to 2026-12-05, `local/hunt/`), and at which rates. The owner's targeted runs (work package 3) start from the last
column.

## Method

1. The function that holds each site: Ghidra `get_function_by_address` through the HTTP bridge (`127.0.0.1:8089`) for the 207
   sites of these keys; ten sites in code Ghidra has no function for were placed from their titles (`0x546D60`, `0x54A6B0`,
   `0x549910`, `0x549C40`, `0x481DB0`).
2. Its owner: the callers of that function, up to five levels, until a callback that the recorder saw. Enemy states are
   entries in data tables; for those the table was followed back to the function that indexes it (`get_xrefs_to`) and from
   there to the enemy's update callback. Hand checks: the picture and the sofa are drawn by `0x549910`/`0x54A6B0` for the
   entities `0x549A70`/`0x54A7E0`; `0x485D90`, `0x485930` and `0x485170` are reached from the states of `0x47DBA0`, `0x4B2C30`
   and `0x4B8700`.
3. Seconds: the sum of "entity-seconds" per callback and rate from the "Where you played" tables of all 25 `report.md`
   (live slots × seconds of play, cutscenes excluded). Each session ran with every key on ("Ini keys off during the
   session: none"), except that early sessions predate the 0.8.0 keys.
4. Code that is not an entity (the player, the camera, the HUD, menus, fades started by events, the main loop) is not in the
   recordings. For it, and for branches that need an event (a grab, the Saint Medallion, a scene fade), the new
   `[debug] site_hits` (below) counts how often the game reaches each site.

"Shown" means a 60/30 Hz comparison in game with a validation file. "Both rates" means the code ran for at least about 30
entity-seconds at each rate, so the existing recordings can be compared without a new run. "60 Hz only" means less than that at
30 Hz (most of the owner's play was at 60).

## Per key

| Key | Sites | Where the sites are (function → owner) | Ran in the recordings, entity-s 60 / 30 | Status |
|---|---|---|---|---|
| `enemy_rolls` | 34 | 30 enemy state functions of 14 enemy types | Andrew's ghost `0x47DBA0` 997 / 108 (shown, `12-ghost-orbit`); Walter `0x4A4D60` 1969 / 562; `0x4C1340` 3095 / 161; `0x4ABF80` 1928 / 73; world 2 ghost `0x4B2C30` 1268 / 57; `0x49BAE0` 1921 / 63; `0x477EB0` 292 / 59; little at 30: `0x4B8700` 1498 / 20, `0x470A80` 7339 / 18, `0x488540` 175 / 27; 60 only: `0x4C9950` 2954, `0x4CCA70` 1003, slug `0x48BD30` 5463, `0x4C1260` 300. Not seen: `0x481870`, `0x481DB0` (table `0x615D78`, read by `0x47E920`, which never ran as an entity) | shown for one enemy; six more have data at both rates; two functions never ran |
| `crawler` | 8 | `0x4755E0`, `0x475900`, `0x476170` → crawler `0x476170` | 355 / 0 (world 2 scene 1, world 4 scenes 10 and 20) | 60 Hz only |
| `haunting` | 21 | eleven functions of the room 302 hauntings | windows `0x54AC50` 2533 / 141, clock `0x546D60`, television `0x54A930`, fridge `0x548F20`, sofa `0x54A7E0` 1266 / 71 each, telephone `0x549600`, figure `0x549C40`, picture `0x549A70` 219 / 16 each, dolls `0x548600` 562 / 0. Not entities: the age and choice on entering the room (`0x547D80`, `0x5480F0`) | shown (age per second, `11-haunting`); the rest has data at both rates, the dolls at 60 only |
| `street_spawn` | 2 | `0x54B9E0` (street spawners in the window view) | not an entity | **shown** 2026-12-06: one window view, 71 s at 60 Hz and 62 s at 30 Hz; new pedestrians 41 / 37 a minute, cars 69 / 76 a minute (see Owner runs) |
| `wanderer` | 2 | `0x4E0680` (the wandering character, world 3 scene 20, first visit) | not seen | never ran |
| `objects` | 22 | 13 scenery callbacks | finale part `0x4E4C50` 487 / 281 (shown, `12-last-fight`); water wheel `0x4EAC70` 482 / 24 and `0x4EAFC0` 86 / 0 (shown, `12-water-wheel`); sliding objects `0x4E3D20` 6267 / 1775 (world 7 scene 32); 60 only: lift doors `0x4DD550` 173, `0x4DBC90` 73, event fade `0x4E58B0` 535, passer `0x4E7270` 388, blinking model `0x4E28E0` 107. Not seen: drifting model `0x4D56A0` (world 1, first visit), rotating object `0x4EA710` (world 4). Not an entity: `0x54F770` (window view) | shown for three; one more has data at both rates; five at 60 only; two never ran |
| `effects` | 38 | 13 functions | torch particles `0x469960` (12 sites, shown, `12-torch`); Eileen's overlay `0x443310` via `0x44ADE0` 8558 / 193; Walter's effects `0x4AA2F0` 1969 / 562; camera shake signs `0x4DF9C0` 41 / 0, `0x4E3330` 11 / 0, `0x4E3790` 22 / 0. Not seen: event fade `0x4E7B30` (world 10 scene 1), `0x4E16A0`, `0x4E5230`, `0x436750`. Not entities: the closing interaction eye `0x4F4B50`, a player action `0x544470`, the main loop's grain and noise `0x4EFBC0` | shown for the torch; two have data at both rates; the shakes at 60 only; the rest needs `site_hits` or never ran |
| `crossfade` | 1 | `0x419500`, the clip blend of every animated actor | not an entity function (called by all of them) | needs `site_hits`; it certainly runs |
| `rumble` | 2 | `0x42CFF0` (main state), `0x4F9110` (vibration) | not entities | **incomplete before 2026-12-06**: in free play the player runs from the tick list at `0x62BC90`, which the key did not patch (0 hits on both calls while the owner felt vibrations); new site `tick-rumble-list`, reached in free play on 2026-12-06 (3 546 / 823 hits, every tick); **owner-verified**: the vibration feels the same at 60 and 30 Hz |
| `approach` | 3 | `0x5424F0` (player), `0x5010E0` (camera) | not entities | needs `site_hits` |
| `eileen_pose` | 14 | Eileen's feet and head `0x43D120`, `0x43D290`, `0x43D3E0`, `0x43D950` | Eileen `0x44ADE0` 8558 / 193; Eileen in the last fight `0x44B110` 487 / 281 | data at both rates |
| `walkers` | 4 | `0x44B110` (Eileen, last fight), `0x4ED000` (Cynthia at the start of world 2) | `0x44B110` 487 / 281 (shown, `12-last-fight`); `0x4ED000` ran on 2026-12-06 in world 2 scenes 1 and 2, 9 + 15 entity-s at 60 Hz only (`tick-walkers-follower*` 1457 hits) | shown for Eileen; the follower ran at 60 Hz only |
| `grab` | 1 | `0x53C250` (player) | not an entity | needs `site_hits` and a grab |
| `medallion` | 2 | `0x53A8D0`, the Saint Medallion's damage | its callers ran (the ghosts and the enemies it hurts) | needs `site_hits` and the medallion in use |
| `dogs` | 10 | dog states `0x48C9D0`, `0x48D3E0`, `0x48D560`, `0x48D9C0`; `0x48C250` (installed by `0x48E690`) | dog `0x492C00` 7068 / 140; `0x48C250` not seen | data at both rates; one function never ran |
| `look_at` | 4 | `0x4FFDA0` (camera), `0x52DBD0` (player) | not entities | shown (the chest turn, `12-second-round`) |
| `camera` | 1 | `0x4FE510` (third-person camera) | not an entity | reached at both rates on 2026-12-06 (16 145 / 2 875 hits); no comparison yet |
| `henry` | 6 | `0x537C30`, `0x534150` (player) | not entities | idle **shown** 2026-12-06: still to the first idle clip 16.9 s at 60 Hz, 16.8 s at 30 Hz (recording), owner 16–18 s at both; breathing not yet triggered; head turn too fast to see |
| `play_time` | 2 | `0x4F75D0`, `0x4F7600` (the save list) | not entities | **owner-verified** 2026-12-06 (see Owner runs): 2 min at 60 Hz added 2 min |
| `screen_fade`, 0.8.0 part | 17 | `tick-screen-fade-const-*` in 11 functions | `0x4E1F80` 669 / 36 (world 6 scene 1); `0x432070` via `0x4D0A00` 638 / 1; `0x4E21F0` 49 / 0. The other eight are event and menu code | needs `site_hits` |
| `hp_bar`, 0.8.0 part | 1 | `0x50E5F2` in `0x50E5C0` (the HP bar shake after a hit) | not an entity | needs `site_hits` and a hit |

## `[debug] site_hits`

New in this work package, off by default (`src/sitehits.c`). At start-up every site whose bound bytes lead into the DLL (the
rel32 of a redirected `CALL` or `JMP`, or a callback address the game pushes) gets a thunk of its own: `pushfd`, a locked
increment of the site's counter for the current rate, `popfd`, then a jump to the DLL function. The rate switch (F7, menus)
moves the counters to the other set. At exit and with the F12 report the log gets one line per key and one per counted site:

```
site_hits (exit): 1234 s at 60 Hz, 210 s at 30 Hz; per key: sites reached of counted, hits at 60 / 30 Hz
site_hits: key tick_haunting       12/14 reached  60 Hz     123456  30 Hz      23456
site_hits:   tick-haunting-clock                VA 0x00546E22  60 Hz       4500  30 Hz        800
```

Limits: float operands and plain immediates are data reads and are not counted (the log names how many sites are counted).
The keys F7 switches (`dog_attack`, `medallion`, `henry` and the older 0.1.0 keys) have their stock bytes at 30 Hz, so their
30 Hz count is 0 by construction.

Tested outside the game: a unit test (`sitehits.c` compiled into a 32-bit test program with three fake sites: a rel32 call, a
callback, and a function that returns the flags it receives) returned 42 for 41 through the rel32 thunk and 42 for 21 through
the callback thunk, carried CF = 1 through the thunk, and counted 2 / 0, 1 / 1 and 0 / 1 hits at 60 / 30 Hz as called. First
run in the game: 2026-12-06, below.

The "30 Hz" set also counts the menus, which run at 30 Hz with `[tick] menus` (`patch_rate_changed(30)` on every menu
opening), so a site reached only in a menu shows 30 Hz hits even when F7 was never pressed.

## Owner runs (work package 3)

### 2026-12-06, new game+ save in the apartment (no tick hunt recording)

Build `798be70` (DLL `77f7e8b2…`), the owner's ini with `[debug] site_hits = 1`. Log kept in
`local/wp3/sh4_60fps-20261206-1027.log`.

Start-up: `build: … size=2793472 sha256=1f846769…6833 match=yes`, `site_hits: counting 178 sites (171 CALL/JMP,
7 callbacks)`, `patches: 360 applied, 4 disabled` (the same as 0.8.1). The game ran 23 minutes and exited normally
(`restore: 360 site(s) restored`), with no crash under the thunks.

`play_time`, owner's observation: the save list showed 6 minutes; the owner closed it, stood still in the apartment for 2 minutes
at 60 Hz and saved again; the list showed 8 minutes (stock at 60 Hz without the fix: 10). The exit dump agrees that the list
code ran through the fix:

```
site_hits (exit): 559 s at 60 Hz, 827 s at 30 Hz; per key: sites reached of counted, hits at 60 / 30 Hz
site_hits: key tick_play_time      1/2  reached  60 Hz          0  30 Hz     232706
site_hits:   tick-play-time-list                VA 0x004F760A  60 Hz          0  30 Hz     232706
site_hits:   tick-play-time-result              VA 0x004F75DE  60 Hz          0  30 Hz          0
```

The 232 706 hits are one per drawn row per frame (the same count as `dev-quicksave-label`, which draws each row's place name),
mostly from 12 minutes in the load/save menu at start-up. `tick-play-time-result` was not reached; which caller uses it is not
known yet.

Other keys reached in the same run: `street_spawn` 2444 / 2443 hits at 60 Hz (the window view, about 41 s; the same as
`tick-knock-width-call`), `effects` `tick-effects-eye-close` 949 / 3 and `tick-effects-filters` 32 525 / 219. F7 was not pressed,
so these are not comparisons.

Gamepad: the right stick in first person felt as before (owner's impression, no recording).

Found by this run: the per-key line printed `key none` for the 23 `screen_fade` sites, because `knob_name` in `src/patch.c` had no
case for `SH4_KNOB_TICK_SCREEN_FADE`; the same name is used when a site group fails verification. Fixed (DLL `c6744675…`,
installed 2026-12-06 10:53); every other knob in `src/sites.h` has a case.

### 2026-12-06, new game+ from room 302 into world 2 (tick hunt `2026-12-06_110219`)

Build DLL `c6744675…` (the `screen_fade` name fix), same ini. Log kept in `local/wp3/sh4_60fps-20261206-1102.log`; recording
`local/hunt/2026-12-06_110219` (18 min, 48 984 ticks, 0 missed, report generated). F7 was pressed 18 times; 789 s at 60 Hz and
288 s at 30 Hz in total (the 30 Hz count includes menus). The owner: the window, the crawl through the hole (switching rates
during it), the idle animation, the world 2 dogs, cutscenes: all the same at both rates.

`street_spawn`: one continuous window view with an F7 switch in it, 4 265 ticks at 60 Hz (71.1 s) and 1 875 at 30 Hz (62.5 s);
`tick-street-spawn-car`/`-ped` were called on every one of those ticks. New street entities after the view opened, counted as
slot lifetimes in the recording:

| | 60 Hz | 30 Hz | Without the fix at 60 Hz |
|---|---|---|---|
| Pedestrians (two callbacks) | 49 in 71.1 s = 41.4 / min | 38 in 62.5 s = 36.5 / min | about 73 / min |
| Cars | 82 = 69.2 / min | 79 = 75.8 / min | about 152 / min |

`henry` idle: in world 2 scene 1, from the first tick with no movement to the first change of the player's animation word
(`0x010A12D8`): 16.93 s at 60 Hz and 16.83 s at 30 Hz (one stop each; stock is 540 ticks from the last input, 18 s at 30 Hz).
Four other stops of 21–27 s at 60 Hz show no change; they were not checked against what the owner did (looking around also
counts as input). Breathing: the owner did not run long enough to trigger it.

Dogs (`0x492C00`, world 2 scene 2, the report's only flagged entity): "state switches /s" 0.168 at 60 Hz and 0.296 at 30 Hz.
That rate is per dog-second including dogs that are not active: slot 5 stayed in state 17 for the whole scene, and slots 6 and
7 spent their first 100 s in state 21. State 21 is the dog walking back: `0x48EB30` sets it when its target type is 100, the
distance check `0x48BE00` holds and the timer `+0x176` is under `fps × 15` (already fps-scaled). It followed state 4 eight times at
60 Hz and never at 30 Hz, always with Henry 450–1 430 units away; attacks from state 4 into 19 came at 120–270 units at both
rates. So the difference follows where Henry was, not the tick. Owner: the dogs feel the same at both rates.

Reached for the first time: `tick-walkers-follower` and `-follower-move` (`0x4ED000`, 1 457 hits, 60 Hz only, in world 2 scenes 1
and 2) and `tick-eileen-pose-head-turn` (`0x43DBDF`, 1 214 hits, 60 Hz only), which is not only Eileen's: she is not in this part
of world 2. The owner: Cynthia walked with Henry at the start of world 2, so both are hers here. F7 was not pressed while she
walked, so her walk has no 30 Hz data yet. Not reached: `rumble` (no vibration happened), `grab`, `medallion`,
`enemy_rolls`, `haunting`, `objects`.

Side effect seen in the recording: with `site_hits` on, the seven callback sites push the address of their thunk, so the
recorder sees the street entities under DLL heap addresses (`0x1E90588`, `0x1E905A0`, `0x1E905B8` in this run) instead of the
DLL functions. The report cannot name them; the order is the order of the sites (`tick-street-ped-callback-a`, `-b`,
`tick-street-car-callback-a`).

### 2026-12-06, Cynthia and the gamepad vibration (tick hunt `2026-12-06_113110`)

Build DLL `c6744675…`. Log kept in `local/wp3/`; recording `local/hunt/2026-12-06_113110` (3 marks: two walks with Cynthia in
world 2 scene 1, the dogs in scene 2). F7 five times; 185 s at 60 Hz and 86 s at 30 Hz.

Cynthia (`0x4ED000`): 99 s at 60 Hz and 25 s at 30 Hz in scene 1; `tick-walkers-follower` 7 499 / 760 hits and
`tick-eileen-pose-head-turn` 7 499 / 760 (the same counts: the head turn is hers). Her work block is the slot's first
allocation (`0x5539A0` on her first tick), so the recorded slot words are her work fields. Per second, from `fields.npz`
(world 2 scene 1):

| Work field | 60 Hz: ticks changed, total change / s | 30 Hz | What it is |
|---|---|---|---|
| `+0x1F0` x, `+0x1F8` z (written by the mover `0x441AE0`) | 64 %, 130 + 63 = 193 | 96 %, 160 + 107 = 267 | her position |
| the same divided by the share of ticks it changed | 302 | 278 | her pace while she moves (sum of x and z) |
| `+0x90` | 47 %, 234 | 100 %, 137 | a distance `0x4ED000` compares with 800 (`0x4ED155`), set in her decisions |
| `+0x190` | 23 %, 3.1 | 56 %, 2.2 | speed |

Her position changes on 64 % of the ticks at 60 Hz, more than the 50 % of full ticks, so the mover runs on the held ticks
too; her pace while moving is 302 vs 278 (1.09; without the fix it would be about 2). `+0x90` is set only on full ticks (47 %)
and is a distance, so its change per second follows how she and Henry moved, not her speed. Eileen's `+0x90` shows the same 47 %
pattern (owner-verified key). The 30 Hz part is only 25 s; the owner: she looked about the same at both rates, hard to judge
because she follows only over a short stretch here.

Vibration: the owner switched rates while fighting the dogs with a gamepad and felt the vibrations about the same, but
`tick-rumble-play` (`0x42D085`) and `tick-rumble-menu` (`0x4F92BA`) had **0 hits** at both rates in this run and the one
before. The player `0x4F81B0` is reached in free play another way: state 6 (`0x42D0E0`), step 2 calls `0x4EFB80`, which runs
`0x62BC64[stack[2]]`; in free play `stack = [6, 2, 1, …]`, so `0x4EF980` runs, and it calls each entry of the zero-terminated
list `0x62BD00[0x00FD5C20]`. List 0 (`0x62BC78`) holds `0x4F81B0` at `0x62BC90`, the only pointer to it in the file. The
motors start only from `0x4F80D0` (`0x553CB0` → `0x406BD0`), which only `0x4F81B0` calls, so every vibration in free play was
played from that list entry, once per tick, and lasted half as long at 60 Hz. New site `tick-rumble-list` (`.data`, the
entry becomes the same stub as the two calls; `tools/gen-sites.py` now accepts `.data`). Built (DLL `00cb4318…`, 365/365
sites) and installed 2026-12-06 11:40.

Run with that build (11:44–11:47, recording `local/hunt/2026-12-06_114436`): `patches: 361 applied, 4 disabled`; one F7 switch
each way; at exit `tick-rumble-list` had 3 546 hits at 60 Hz and 823 at 30 Hz (one per tick of free play), the two call sites
still 0, no crash. The stub passes every second tick at 60 Hz to `0x4F81B0`, so the player steps 30 times a second at both
rates. Owner, taking hits with the gamepad at both rates: the vibration feels the same.

## What is still unexplained

- `0x47E920` reads the state table that holds `0x481870` and `0x481DB0`, but no recorded callback is or calls `0x47E920`; which
  enemy it is has not been identified.
- `0x48C250` (under `dogs`) is installed as an entity callback by `0x48E690` but never appeared in the recordings. (`0x4ED000`,
  Cynthia, ran on 2026-12-06.)
- "Both rates" rows have the data but have not been compared for the behaviour each key changes; `tools/tickhunt/report.py`
  already does that per callback, and none of them is flagged in the reports (`docs/plans/v1-plan.md`, work package 1).
