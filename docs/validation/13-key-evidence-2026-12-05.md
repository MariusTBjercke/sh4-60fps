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
| `street_spawn` | 2 | `0x54B9E0` (street spawners in the window view) | not an entity | needs `site_hits` (the window look) |
| `wanderer` | 2 | `0x4E0680` (the wandering character, world 3 scene 20, first visit) | not seen | never ran |
| `objects` | 22 | 13 scenery callbacks | finale part `0x4E4C50` 487 / 281 (shown, `12-last-fight`); water wheel `0x4EAC70` 482 / 24 and `0x4EAFC0` 86 / 0 (shown, `12-water-wheel`); sliding objects `0x4E3D20` 6267 / 1775 (world 7 scene 32); 60 only: lift doors `0x4DD550` 173, `0x4DBC90` 73, event fade `0x4E58B0` 535, passer `0x4E7270` 388, blinking model `0x4E28E0` 107. Not seen: drifting model `0x4D56A0` (world 1, first visit), rotating object `0x4EA710` (world 4). Not an entity: `0x54F770` (window view) | shown for three; one more has data at both rates; five at 60 only; two never ran |
| `effects` | 38 | 13 functions | torch particles `0x469960` (12 sites, shown, `12-torch`); Eileen's overlay `0x443310` via `0x44ADE0` 8558 / 193; Walter's effects `0x4AA2F0` 1969 / 562; camera shake signs `0x4DF9C0` 41 / 0, `0x4E3330` 11 / 0, `0x4E3790` 22 / 0. Not seen: event fade `0x4E7B30` (world 10 scene 1), `0x4E16A0`, `0x4E5230`, `0x436750`. Not entities: the closing interaction eye `0x4F4B50`, a player action `0x544470`, the main loop's grain and noise `0x4EFBC0` | shown for the torch; two have data at both rates; the shakes at 60 only; the rest needs `site_hits` or never ran |
| `crossfade` | 1 | `0x419500`, the clip blend of every animated actor | not an entity function (called by all of them) | needs `site_hits`; it certainly runs |
| `rumble` | 2 | `0x42CFF0` (main state), `0x4F9110` (vibration) | not entities | needs a gamepad run with `site_hits` |
| `approach` | 3 | `0x5424F0` (player), `0x5010E0` (camera) | not entities | needs `site_hits` |
| `eileen_pose` | 14 | Eileen's feet and head `0x43D120`, `0x43D290`, `0x43D3E0`, `0x43D950` | Eileen `0x44ADE0` 8558 / 193; Eileen in the last fight `0x44B110` 487 / 281 | data at both rates |
| `walkers` | 4 | `0x44B110` (Eileen, last fight), `0x4ED000` (the follower) | `0x44B110` 487 / 281 (shown, `12-last-fight`); `0x4ED000` not seen | shown for Eileen; the follower never ran |
| `grab` | 1 | `0x53C250` (player) | not an entity | needs `site_hits` and a grab |
| `medallion` | 2 | `0x53A8D0`, the Saint Medallion's damage | its callers ran (the ghosts and the enemies it hurts) | needs `site_hits` and the medallion in use |
| `dogs` | 10 | dog states `0x48C9D0`, `0x48D3E0`, `0x48D560`, `0x48D9C0`; `0x48C250` (installed by `0x48E690`) | dog `0x492C00` 7068 / 140; `0x48C250` not seen | data at both rates; one function never ran |
| `look_at` | 4 | `0x4FFDA0` (camera), `0x52DBD0` (player) | not entities | shown (the chest turn, `12-second-round`) |
| `camera` | 1 | `0x4FE510` (third-person camera) | not an entity | needs `site_hits`; it runs in every third-person scene |
| `henry` | 6 | `0x537C30`, `0x534150` (player) | not entities | needs `site_hits` (idle, breathing, head turn) |
| `play_time` | 2 | `0x4F75D0`, `0x4F7600` (the save list) | not entities | needs `site_hits` and one look at the save list |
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
the callback thunk, carried CF = 1 through the thunk, and counted 2 / 0, 1 / 1 and 0 / 1 hits at 60 / 30 Hz as called. Not
tested in the game yet: that is the first run of work package 3.

## What is still unexplained

- `0x47E920` reads the state table that holds `0x481870` and `0x481DB0`, but no recorded callback is or calls `0x47E920`; which
  enemy it is has not been identified.
- `0x4ED000` (the follower under `walkers`) and `0x48C250` (under `dogs`) are installed as entity callbacks by `0x4ED1B0`/
  `0x4ED2D0` and `0x48E690` but never appeared in the recordings.
- "Both rates" rows have the data but have not been compared for the behaviour each key changes; `tools/tickhunt/report.py`
  already does that per callback, and none of them is flagged in the reports (`docs/plans/v1-plan.md`, work package 1).
