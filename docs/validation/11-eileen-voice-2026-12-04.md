# Eileen reads the blood texts faster than the text (2026-12-04)

Owner, world 3 at 60 Hz: "på 60 Hz så leser Eileen opp tekstene som står skrevet i blod rundt omkring i
forest world raskere enn teksten". F11 mark at 22:37:14 in `local/hunt/2026-12-04_210714` (world 3 scene 23, 60 Hz).

**A regression of 0.6.0**, not a stock per-tick error: two of our fixes corrected the same counter.

## Cause

`0x44C3E0` plays her lines. The blood texts are in the table `0x614B10` (16 places, stride 0x30; scene at `+0x20`, text
number at `+0x24`), the lines in `0x614510` (or `0x614830` when her condition is 0.5 or worse). The first line of a text
starts one voice file, and the text changes when the tick counter `+0x304` reaches the line's `+0x0C` × 30 / 30.

- `[tick] dialogue` (0.1.0) doubles the limit at 60 Hz (`0x44C4D4`, `1E` → `3C`), for a counter that runs 60 times a second.
- `[tick] eileen` (0.6.0) keeps the same counter at 30 a second (`eileen_held_end` in `src/patch.c`).

With both on, as in the shipped ini, the text ran at half speed at 60 Hz. The voice is a sound file and kept its speed.
Lines that only wait for the voice (`+0x0C` = 0) were right, which is why the hospital did not show it.

## Measured (0.6.0 code, DLL `c3fa4077…2190`)

Time in her reading state (18), from `events.bin.gz`; "table" is the last line's limit / 30.

| Place | Rate | Table | Reading state |
|---|---|---|---|
| scene 23, text 9 | 60 Hz | 12.3 s | 24.3 s |
| scene 23, text 12 | 30 Hz | 16.5 s | 16.7 s |
| scene 19, text 2 | 60 Hz | 10.0 s | 25.6 s (probably with the introduction line, which plays once) |
| scene 23, text 16 | 60 Hz, F7 to 30 Hz after 21.9 s | 18.7 s | 22.0 s |

The last one ended four ticks after F7: the switch put the limit back to 1×, which the counter had already passed.

## Fix

`0x44C3E0` is called from Eileen's update only (`0x44AF87`, and our stub). When `[tick] eileen` is on, the `dialogue` site
now stays stock (`src/enginefix.c`), and the log says `dialogue is covered by eileen=1`. The counter runs at 30 a second at both
rates, so F7 during a text does not move it either. `dialogue` still works alone when `eileen` is off.

The other patched sites were checked for the same overlap: every function reached by direct calls from the part of her
update that is held, against `data/sites.json`. Only the clip sites (`anim_step`, `crossfade`) are reached, and those are stepped elsewhere on
every tick. The overlay `0x443310` is called from a callback of its own (`0x44A3C0`).

## Result

DLL `e9439b9d…f7de`, `sites: 280/280 verified`, log line `[tick] dialogue is covered by eileen=1`. Session
`local/hunt/2026-12-04_225156`, scene 23, text 16, the one that was marked: 18.68 s in the reading state, 18.67 s in the table. The
owner pressed F7 to 30 Hz and back during the text (22:52:43 and 22:52:49), so 82 % of the ticks were at 60 Hz.

Owner: "Teksten følger stemmen nå, og forsøkte å trykke F7 midt i en opplesing".

## Also in this session

The report flagged `0x4E0B10` (world 3 scene 23) as turning twice as fast at 60 Hz. It stands still. Its stored quaternion is
rounded (length 0.99997), and `quat_angle` read that as 0.023 rad per tick. `tools/tickhunt/report.py` now divides by the lengths.
