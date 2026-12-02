# World 2 ghosts: per-tick rolls — 2026-12-02

Build: DLL 0.5.0 plus `[tick] ghost_attack`, exe sha256 `1f846769…6833`
Runs: the owner in the world 2 subway room with two ghosts (scene 7). Run 1 without the fix
(`sh4_60fps_report_2026-12-02_16-08-57.txt`, low HP, about 15 s at 60 Hz and 30 s at 30 Hz).
Run 2 with `ghost_attack = 1`, full HP, about 25 s at 60 Hz then F7 and about 38 s at 30 Hz
(`…_16-24-15.txt` at 60, `…_16-24-54.txt` at 30). `[debug] entities = 1` in run 1.

## Report

The owner asked whether the ghosts that drain Henry's life move or act twice as fast at 60 Hz.

## Findings

- **Movement is in seconds.** The ghost update `0x4B2C30` (slots 5 and 7) moves with speed × dt
  and damps its velocity with `0x614FF4^8` per tick (`1 / (1 + dt)`, roughly the same decay per
  second at both rates). `ent:` speeds in run 1: mostly 90–500 units/s at 60 Hz and 15–570 at
  30 Hz, with about half the distance per tick at 60.
- **The life drain is in seconds.** The player tick `0x539030` adds 1/fps to `0x010A1E90` and every
  5.0 s calls `0x52D0B0` with an amount scaled by fps (`0x539156`–`0x5391C4`). Drops in both runs
  come about 5 s apart at both rates.
- **Six decisions are per-tick dice rolls** `0x4215D0() < p` (rand / RAND_MAX): `0x4AD983`
  (sound, p = 0.01 once its timer runs out), `0x4AE744`, `0x4B02A4`, `0x4B0AEF`, `0x4B252A`
  (behaviour switches, 0.001) and `0x4B08CF` (in `0x4B04D0` sub 1, once its timer ran out:
  actions 0/1/2 at 0.001/0.0015/0.002, sub 3 at 0.005, else the same roll next tick). At 60 Hz
  each came up twice as often per second.
- A per-tick spring `0x4216D0` (37 callers, the ghosts' flicker and head turn among them) runs
  twice as often at 60 Hz. Visual only; not patched.

## Fix

Sites `tick-ghost-roll-sound`, `-4ae5e0`, `-4afe90`, `-action`, `-4b04d0`, `-4b23a0`, knob
`[tick] ghost_attack`: each `CALL 0x4215D0` goes to a DLL wrapper that returns the value × rate/30
above 30 Hz, so `p` per tick becomes `p × 30/rate`. The wrapper reads the rate; nothing is switched.

## Result

Run 2 HP history (attacks are the drops of about 10, the drain the drops of 2–4):

| | 60 Hz (~25 s) | 30 Hz (~38 s) |
|---|---|---|
| Attacks | 2 (−11.4, −9.2), 0.08/s | 4 (−10.6, −9.8, −10.8, −12.3), 0.11/s |
| Drain drops | 3 (−2.2, −2.8, −2.4), ~5 s apart | 5 (−2.8, −2.4, −2.5, −4.2, …), ~5 s apart |

Owner: no clear difference between 60 and 30 Hz with the fix.

## Open

- The samples are small; the attack rate per second is not a precise measurement, and run 1 had
  too little time at 60 Hz for a before/after number.
- Which of actions 0/1/2 is the drain attack was not identified.
