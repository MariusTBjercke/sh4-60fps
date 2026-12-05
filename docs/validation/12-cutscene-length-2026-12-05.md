# A cutscene that seemed to end earlier at 60 Hz — 2026-12-05

Owner: in room 302 (world 1 scene 1) a cutscene "cut a little earlier" at 60 Hz the first time; at 30 Hz, and at 60 Hz again, it seemed as
long. Run `local/hunt/2026-12-05_135548` (13:55–16:50), DLL `a05d405d…` (0.8.0 plus `b14641d` and `1095fa0`), 364 sites ok, the shipped
`[tick]` set. Mark at 16:13:33 (60 Hz, world 1 scene 1).

## The numbers

The scene was played three times at 60 Hz and once at 30 Hz. `sh4_60fps.log` times the scene from `tick: cutscene running` to
`tick: cutscene ended`; the recording gives the frame the scene hands over to play (the scene's actor slot `0x1C`, callback `0x43BA60`,
becomes `0x401000` and Eileen's slot `0x1E`, `0x44ADE0`, starts).

| Start | Rate | Log length | Hand-over to play | Log tail after the hand-over |
|---|---|---|---|---|
| 16:12:30.5 | 60 | 53.44 s | 52.97 s | 0.47 s |
| 16:13:49.1 | 30 | 54.06 s | 53.12 s | 0.94 s |
| 16:14:59.7 | 60 | 53.69 s | 53.22 s | 0.47 s |

The scene itself is as long at both rates: the 30 Hz hand-over lies between the two 60 Hz ones (±0.13 s, which is the spread between the
two 60 Hz runs). The whole difference in the log is the tail: `[tick] scene_lock` calls a scene ended after `SCENE_QUIET` = 30 ticks with no
scene frame (`src/ticktoggle.c`), which is 0.5 s at 60 Hz and 1.0 s at 30 Hz. That is the DLL's own detector, not something in the game.

## Also in the run

- No warning and no fault in `sh4_60fps.log`. 16 F7 presses (15:40–15:51 in world 8, 16:13–16:14 in world 1), the rest of the 672
  rate switches are menus; 72 quick saves and 23 quick loads, none stopped or failed.
- The tick hunt report flags the player's `forward` word (the per-tick input, seen in every run since 2026-12-03) and a few rows with
  little 30 Hz data (Eileen in world 8 scene 21: 46 samples at 30 Hz; the world 4 scene 40 creatures `0x4AD030`: no 30 Hz seconds here,
  and nothing flagged in `local/hunt/2026-12-05_114730`, which had 193 s of them at 30 Hz).

## Open

- What the owner saw end early the first time is not in the data; the hand-over came 0.15 s before the 30 Hz run, within the spread.
