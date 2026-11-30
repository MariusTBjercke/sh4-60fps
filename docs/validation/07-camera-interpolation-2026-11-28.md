# Item 07 — camera interpolation prototype — 2026-11-28

Builds: DLL 0.5.0, exe sha256 `1f846769…6833`. Three test builds, same config unless stated:
`[core] enabled = 1`, `[time] present_fps = 60`, `match_dt = 0`, `experimental = 1`,
`[telemetry] csv = 1`, `flush_frames = 60`.

| Build sha256 | Mode | What it tests |
|---|---|---|
| `c9353893…5889` | `[interp] camera = 1` | 60/30 split + camera blend at BeginScene |
| `fba95a8b…e71e4` | `camera = 2` | split only, no blend, view trace |
| `9c12ef9b…cdec` | `camera = 2` | split + `interp-keep-frame-update` (`0x4EFBC0` runs every frame) |

## Run 1 — camera=1 blend

Owner route (apartment), 2026-11-28 09:34. Telemetry `run-20261128-093404.csv`: 7002 rows /
116.78 s, tick deltas `{0: 3500, 1: 3501}`, `period_us=16666`, `dt_used=0.033333`, states
0/1/3/4/6/7, `present_us` mean 334.5 / median 321 / p99 491. The 60/30 split held.

Log: **7001 blends, 1289 snaps, max distance 1391.23, max angle 2.51 rad**. The owner reported
"kanskje smoothere, men mye blinking av 'lys' … veldig intenst".

The snaps are not camera cuts. `0xF8D590` at BeginScene is the identity in the menu
(`t=(0,0,0) r=(1,0,0)`) and alternates between unrelated matrices in gameplay; the blend source is
wrong. The blend math itself matched the game's combined matrix to 0.000000, so the failure is the
source, not the multiplication.

## Run 2 — camera=2 split only, no blend

Owner run 09:39:45, 71.87 s, `run-20261128-093945.csv` (build `fba95a8b`): 4308 rows, tick deltas
`{0: 2153, 1: 2154}`, `period_us=16666`, `dt_used=0.033333`, states 0/1/3/4/5/6/7 (1150 rows in
state 6), `present_us` mean 340.8 / median 322 / p99 591.

Owner: the blinking is still very strong. New hypothesis: it is not the lights; the **extra frames
are black** (normal image ↔ black screen). This fits `FUN_0055ABF0`: it presents, then clears the
backbuffer; if the skipped update also skips the draw, the next Present shows the clear.

## Run 3 — camera=2 + keep-frame-update

Owner run 09:44:41, `run-20261128-094441.csv` (build `9c12ef9b`, 5 sites verified, 2 applied): only
143 rows / 2.35 s, states 0/1, tick deltas `{0: 71, 1: 71}`. The owner closed during the **intro
videos** because the blinking was already visible there and on the main menu; gameplay was not
reached.

The new site `interp-keep-frame-update` (`0x4150FF`, `75 05` → `90 90`) makes `0x4EFBC0` run on
skipped frames; it did **not** remove the intro/menu flicker. Therefore the intro/menu draw is not
covered by `0x4EFBC0`, or the black frame is produced by another path (the Clear/Present sequence).
Gameplay with this site is untested.

## What is proven

* The 60/30 split works mechanically: 60 presents/s, 30 ticks/s, `dt=1/30`, across three builds.
* The camera blend math is correct (combined matrix matches the game to 0.000000), but `0xF8D590`
  at BeginScene is not a stable main-camera source.
* The black extra frames occur on non-gameplay paths (intro/menu) and are not fixed by keeping
  `0x4EFBC0`; the owner closed before any gameplay test of that build.
* `interp-keep-frame-update` verifies 5/5 and is applied only with `camera=1/2`, `present_fps=60`,
  `match_dt=0`.

## What is not proven

* Whether gameplay with `interp-keep-frame-update` still shows black frames.
* Where the intro/menu draw happens, and where the gameplay 3D draw happens relative to
  `0x42D1A0`/`0x4EFBC0`.
* Whether the black frame is exactly the `Clear` result; the owner's report is visual only.
* Any successful camera smoothing. Item 07 remains **in progress**; `camera=1` is known bad and
  must not be used for play.

## Code-level root cause (later 2026-11-28)

No game run; Ghidra on program `/SH4/SILENT HILL 4.exe` (HTTP bridge), main loop disassembly
`0x4150A0`–`0x41523B`, decompiles of `0x42D1A0`, `0x553850`, `0x53FAC0`, `0x55C650`, `0x4EFBC0`,
`0x55ABF0`, `0x4215D0`, and `get_xrefs_to 0x55C650` (≥ 40 callers, all entity/state callbacks).

The scene draw is inside the tick: entity callbacks update and draw in one function, so the
skipped tick draws nothing and the extra Present shows the clear. This matches the owner's
"normal ↔ black" report in runs 2 and 3 and the identity/alternating view in run 1. It is a
code-level proof; no frame capture was taken. See Q18.

## Next

See `docs/plans/handoff-prompt.md`. The immediate work is to stop the split from presenting black
frames (suppress the extra Present and/or skip the Clear as a diagnostic), gate the split to
gameplay, and find the draw path that must run every frame. Raw CSVs/meta are in `local/telemetry/`.
