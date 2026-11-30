# 09 — First strategy-A build (build verification)

Status: **build verified 2026-11-29; in-game run pending.** This file is evidence for the build and
the site table only. Do not read it as a gameplay validation until the checklist below has been run
by the owner.

## What was built

* Version **0.9.0** (`src/sh4.h`, `src/version.rc`, `CHANGELOG.md`).
* `cmd /c build.bat` → `build\sh4_60fps.dll`, 245 760 bytes, SHA-256
  `227EC39BFC7641005D039406A322F6708E2DEBEE0C48BBA2D9C6514DDB512234`.
* `python tools\verify-sites.py` → **12/12 sites ok**; `--search` also **12/12**.
* `python tools\gen-sites.py --check` → up to date.
* `powershell -ExecutionPolicy Bypass -File tools\check-repo.ps1` → all checks passed.
* The DLL is 32-bit (`/MACHINE:X86`, static CRT), file/product version 0.9.0.0.

## The 12 sites

Five existing sites are unchanged; seven are new. All are verified byte-for-byte against the
installed build and located once by their masked signature.

| id | VA | original → patched | knob |
|---|---|---|---|
| `sched-period-divisor` | `0x414EFB` | `1E` → `3C` | `present_fps` |
| `fps-global-init` | `0x40316F` | `1E 00 00 00` → `3C 00 00 00` | `fps_global` |
| `interp-keep-frame-update` | `0x4150FF` | `75 05` → `90 90` | `interp_camera` |
| `dt-const-rdata` | `0x5B7E80` | `89 88 08 3D` → `89 88 88 3C` | `legacy_130` |
| `dt-const-inline` | `0x4116BB` | `89 88 08 3D` → `89 88 88 3C` | `legacy_130` |
| `anim-timebase-boot` | `0x414E0A` | `00 00 F0 41` → `00 00 70 42` | `anim_fps` |
| `anim-timebase-init` | `0x418C9D` | `00 00 F0 41` → `00 00 70 42` | `anim_fps` |
| `window-look-uninit-draw` | `0x54FCB1` | `8B 74 24 0C` → `31 F6 90 90` | `window_look` |
| `tick-fade-step` | `0x41514A` | `04` → `02` | `tick_fade` |
| `tick-particle-gate-4` | `0x53C57D` | `03` → `07` | `tick_gates` |
| `tick-particle-gate-32` | `0x53C664` | `1F` → `3F` | `tick_gates` |
| `tick-hit-spark-gate` | `0x5455BD` | `03` → `07` | `tick_gates` |

The animation sites are the important ones: the clip player has its own 30.0f timebase, so without
them every animation (and therefore every footstep and the head bob) runs 2× at 60 Hz. The window
site removes the uninitialised tail call that the 60 Hz tick reaches sooner. The `1/30` constant is
deliberately **not** patched by the strategy-A config.

## Test ini (strategy-A baseline)

Install with `tools\install.ps1`, then write this `sh4_60fps.ini` next to the DLL. All new behaviour
is off by default; this is the one deliberately aggressive configuration.

```ini
[core]
enabled      = 1
log          = 1

[time]
present_fps  = 60
fps_global   = 60
legacy_130   = 0
anim_fps     = 60
experimental = 1
match_dt     = 0

[fixes]
window_look  = 1

[tick]
fade         = 1
gates        = 1

[interp]
camera       = 0
actors       = 0
replay       = 0
blend        = 0
redraw_targets = 2

[telemetry]
csv          = 1
flush_frames = 600
census       = 0
```

Expected log markers after the title screen:

```
sh4-60fps 0.9.0 loaded
knobs: present=1 fps_global=1 legacy_130=0 anim=1 window=1 fade=1 gates=1 interp=0
sites: 12/12 verified, 3 disabled
patches: 9 applied, 3 disabled
clock: period=166666 ticks = 16666 us, qpf=10000000, qpc_ok=1
clock: fps_global=60 expected=60 match=yes dt=0.016667 frame=...
```

`9 applied` = scheduler + fps global + 2 animation + window + fade + 3 gates; `3 disabled` =
`interp-keep-frame-update` + the two `legacy_130` constants. If the log says `legacy_130=1`, the old
`match_dt=1` alias is active and the 1/30 constant **is** being patched; that is not this test.

## In-game checklist

Baseline first (`[core] enabled = 0`, same save and route), then the strategy-A run. Record both.

- [ ] Stock baseline: usual route wall-clock, two window looks, footsteps, film grain, fade.
- [ ] Strategy A: log shows 12/12, 9 applied, `fps_global=60 expected=60`, `dt=0.016667`.
- [ ] Animation: walk and idle cycles have the same wall-clock length as stock; a footstep lands on
      the same visual contact, not twice as often.
- [ ] Head bob has the same period as stock (the eye motion is the animated body).
- [ ] Film grain is **full-screen**, not the half-screen artifact from the old `1/30` patch.
- [ ] Two consecutive window looks: no crash, the look still ends normally.
- [ ] Door/room fade takes about the same wall-clock time as stock.
- [ ] Particle streaks and the melee hit spark have the same cadence as stock.
- [ ] Route wall-clock: record it. The turn-step fix is **not** in this build, so the old 12.2 %
      delta may persist if mover B is live; that is expected, not a regression.
- [ ] Normal exit: `process exit` in the log, no WER event; game folder restored afterwards.

## A/B controls (one key at a time)

| Run | Change | Expected |
|---|---|---|
| 1 | `[core] enabled = 0` | 0 applied; stock behaviour. |
| 2 | test ini above | 9 applied; animation/gait correct, film grain full, window look safe. |
| 3 | `anim_fps = 30` (rest unchanged) | 7 applied; footsteps/head bob visibly 2× — confirms the animation fix. |
| 4 | `[fixes] window_look = 1`, stock `present_fps = 30`, rest stock | 1 applied; two window looks behave as stock (no regression). |
| 5 | `legacy_130 = 1` (diagnostic only) | 11 applied; half-screen film grain and halved timers return — confirms why 1/30 must stay. |

## Agent smoke test (0.9.0, 2026-11-29 16:17)

Installed with the test ini above (sha256 `227ec39b…` as built); intro/title for 30 s, normal
exit, save hash `93492BB4` unchanged. Log: `knobs: present=1 fps_global=1 legacy_130=0 anim=1
window=1 fade=1 gates=1 interp=0`, `sites: 12/12 verified, 3 disabled`, `patches: 9 applied, 3
disabled`, `clock: period=166666 ticks = 16666 us`, `fps_global=60 expected=60 match=yes
dt=0.016667`. Telemetry (`run-20261129-161747.csv`): 1 739 rows, frame interval median 16.666 ms,
p99 17.624 ms, tick deltas `{1: 1738}`.

## Owner run (0.9.0, 2026-11-29 16:19-16:25)

Same ini, about 6 minutes in the apartment. Owner's note (translated): "It didn't crash at the
window as before, and the film grain covered the whole screen. I still think the footsteps were
faster, and so were moving UI elements such as the interaction icon (blinking eye) and the
blinking low-HP bar; knocking on the window also went faster, I could spam left click and get more
knocks than usual, and things like that. But it was also surprisingly smooth with some of the things
happening around me. Things may have gone faster than before. I forgot to go through a door."
They asked for an on/off switch to compare.

Telemetry (`run-20261129-161954.csv`): 20 871 rows over 350.9 s, frame interval median 16.665 ms,
p95 16.908 ms, p99 17.811 ms; `period_us` 16666, `dt_used` 0.016667; tick deltas
`{0: 170, 1: 20700}`. Log as in the smoke test; no warnings, normal exit.

* **Pass:** window look (no crash), full-screen film grain, a steady 60 Hz tick.
* **Reported 2×:** the blinking UI (interaction eye, low-HP bar) and the window knock rate —
  tick-counted, not in this build. Footsteps "still faster" is not yet confirmed: the animation
  timebase has no other writer (`0x417DF0`, `0x418C90`; readers `0x418D10`, `0x4180A0`,
  `0x4180C0`, `0x419090` all scale by `0xED57DC`) and the exe has no literal `MOV [reg+0x38],
  0x80/0x100/0x200` step write, so an A/B on the same spot is needed (the turn rate, which is
  still 2×, can make walking feel faster).
* Not tested: the door fade.

## In-game switch (0.9.1)

`F7` switches 60 Hz ↔ stock 30 Hz in game (`docs/architecture/DLL.md`, "In-game switch"). Agent
smoke test (intro/title, two F7 presses via `keybd_event`, normal exit, save unchanged):

```
tick: stock 30 Hz simulation (F7) at frame 845: period=333333 fps=30 anim step=256, 8/8 sites switched
tick: 60 Hz simulation (F7) at frame 1030: period=166666 fps=60 anim step=128, 8/8 sites switched
tick: 2 F7 switch(es); ended at 60 Hz
restore: 9 site(s) restored
```

The CSV (`run-20261129-163229.csv`) shows `period_us` 16666 for rows 0–844, 33333 for rows 845–1029
(185 frames in 6.13 s) and 16666 again from row 1030.

## Owner A/B with F7 (0.9.1, 2026-11-29)

Owner's note (translated): "I think the time it takes to walk from one side of the corridor to
the other is the same in both modes, but the head bob and the sounds together are faster at 60.
The eye and the HP bar: I can confirm they are faster, yes."

* Walk distance per second: wall-clock correct (as `0x52EEE0` predicts).
* Head bob and footstep sounds: **2× at 60 Hz** — the animation timebase fix did not cover them.
* Interaction eye and low-HP bar blink: **2× at 60 Hz** (tick-counted UI, not in this build).

Code-level, the player's clip should already be correct: `0x52E980` sets the rate on
`player+0x1B8` from the state table `0x694C0C` (optionally `× player+0x3D0`, `÷ player+0x3D4`)
through `sgAnimeSetRate` (`0x4180A0`, `step = rate × 0xED57DC`), and the actor controller
`0x44ECD0` steps it with `sgAnimeStep` (`0x4192A0`). The only per-tick term found there is the
clip crossfade `0x419580` (`weight += speed` per tick, 2× fast at 60 Hz; a short blend, not a
cadence). The two `× 0.033333335` accumulators `0x534590`/`0x534620` update `player+0x84`, the
angle of a point circling the player at radius 13 / 9.1 — not the walk cycle. In the apartment the
view is first person, so the bob may come from a camera path rather than the body.

DLL 0.9.2 logs the player clip's playhead advance per second (`anim:` lines) so one run at both
rates decides between "the clip is 2×" and "the bob is elsewhere".

### Owner run with 0.9.2 (2026-11-29 16:46-16:49)

Walked the corridor at 60 Hz, `F7` to 30 Hz at frame 5060, back at 6314; no `anim:` line. The
probe found nothing to report. `0xFD5BA0` is written only by `0x52CD30`/`0x52D360` and points at
`0x010A0F20 + i × 0x108` dwords (two entries). *Correction (0.9.4 pass):* this **is** the player
struct — `0x530130`, `0x535760` and `0x52E980` all use its state at `+0x214`/`+0x3B8` — and not a
camera struct as first written here; it is not in the entity slot table, which is why the 0.9.3
slot probe misses the player too. Why the 0.9.2 read of `+0x1B8` logged nothing is not resolved.

DLL 0.9.3 probes every entity slot instead; the clip work comes from `0x45CC10`
(`slot+0x414` kind 1..0x12 → `[slot+0x408]+0x30`, else `[slot+0x40C]`) and `0x55C3B0`
(`model+0xE0`). Smoke test: heartbeat `anim: 60 Hz no moving clip; 0 slot(s) with a clip work`
on the title screen (no actors), F7 both ways, normal exit, save unchanged.

### Owner run with 0.9.3 (2026-11-29 16:59-17:03)

Owner's note (translated): "In first person it was still clearly faster head bob and footstep
sound, while in third person it seemed very similar between both modes, so there it seems you have
got it right. Things felt generally very good in third person from the limited test, but the
dialogues just 'flew by': when Eileen started talking, the subtitle went past quickly, which also
made her start a new block of dialogue before the first one had finished. The door transition in
first person is a little faster, but that is not a problem."

`anim:` lines (verbatim, timestamps cut):

```
anim: 60 Hz no moving clip; 0 slot(s) with a clip work          (apartment, first person)
anim: 60 Hz 60.0 ticks/s, timebase 128; clip-s per s / step: s23 1.000/128   (third person)
anim: 30 Hz 30.0 ticks/s, timebase 256; clip-s per s / step: s23 0.500/128   (after F7, cached step)
anim: 60 Hz 61.0 ticks/s, timebase 128; clip-s per s / step: s5 1.016/128 s7 0.897/76 s9 0.513/70
```

* **Third person:** the entity clip (slot 23) plays at 1.00 clip-s per s at 60 Hz — the
  animation timebase fix works, matching the owner's "very similar".
* **After F7 to 30 Hz** the playing clip kept step 128 and ran at 0.50 until its next clip; fixed
  in 0.9.4 by rescaling on the switch.
* **First person:** no slot clip at all — the player struct `0x010A0F20` is outside the slot
  table. The footstep is still `0x535760` (the only `PUSH 0x9C4B` in the exe, `0x53593E`), played
  only on map 7/0xC (the apartment). After each step it sets `player+0x3D4 = 20.0` and
  `+0x3D0 = 0.3`; `0x52E980` divides the walk clip rate by `+0x3D4` while it is above 1 and
  subtracts **1.0 per tick** (`0x52EA11 FSUB [0x5B729C]`). At 60 Hz the slow-down after each
  step lasts 0.32 s instead of 0.63 s, so the next step comes sooner: faster footsteps and head
  bob, with the same walking distance. Third person never sets the ramp, which is why only first
  person was affected.
* **Dialogue too fast** (new): subtitles and voice lines advance on ticks; Eileen's next block
  starts before the current line ends. Not located yet.
* Door fade in first person slightly short: noted, accepted by the owner.

### DLL 0.9.4

`[tick] step_ramp = 1` patches the decrement operand to the read-only 0.5f at `0x5B72A0` (49
readers, no writer): the ramp now lasts 38 ticks at 60 Hz = 0.63 s, as 19 ticks at 30 Hz. The
one-tick `× 0.3` (`+0x3D0`) is not compensated (one tick = 16.7 ms instead of 33 ms). Agent smoke
test: `sites: 13/13 verified`, `patches: 10 applied`, `knobs: ... step_ramp=1`, F7 9/9 sites both
ways, normal exit, save unchanged.

### Owner run with 0.9.4 (2026-11-29 17:12-17:14)

Log: `knobs: ... step_ramp=1`, `patches: 10 applied`, F7 at frames 3554 and 3807, both 9/9.
Owner's note (translated): "Unfortunately not quite there yet, the head bob is still faster" and
"it also applies to the sound, as before." So `step_ramp` did not remove the 2x cadence: the
slow-down ramp is not the main cause, or not the only one. The first-person camera is built from a
node's world matrix (`0x4F3000` → `0x010774F0` → `0x4EF7F0` → `0xFD5B00`/`0xFD5AC0`, eye
translation at `0xFD5AF0`..`F8`), which points at the player's own clip driving both the bob and
the foot-node footstep test in `0x535760`.

DLL 0.9.5 logs the player struct's clips directly (`player:` lines). Agent smoke test: no player on
the title screen (no lines), normal exit, save unchanged; the scripted F7 presses were correctly
ignored because another window had focus (foreground pid ≠ game pid).

### Owner run with 0.9.5 (2026-11-29 17:19-17:21)

Apartment only; 60 Hz, F7 to 30 Hz at frame 3948, back at 4851. Every `player:` line, at both
rates, read:

```
player: 60 Hz struct 010A0F20 state 0 ramp 0.00; work+1B8 00000000 -; model work 00000000 -
```

So the struct `[0xFD5BA0]` has no model, no clip work and no ramp in the apartment: `step_ramp`
had nothing to act on there, and the first-person cadence is not in that struct. The player
*entity* is a slot: `0x553850` calls each slot's callback (`slot+0x404`) with the slot base
(`0x011B6020 + i × 0x430`), and `0x534AE0`/`0x535760` read the model at `slot+0x1B0`. The 0.9.3
slot probe looked for the model at `+0x408`/`+0x40C` (the generic actor layout), which the player
slot does not use.

**Correction:** the 0.9.4/0.9.5 `tick-step-ramp-decrement` operand `0x5B72A0` is **16.0f**, not
0.5f (caught by the parallel first-person pass, `docs/re/FIRST-PERSON.md` §2.2; confirmed from the
file bytes `00 00 80 41`). 0.9.6 points it at `0x5B79E0` (`00 00 00 3F`, 100+ readers, no writer).

### DLL 0.9.6

The `fp:` line counts footstep events and camera eye-height peaks per second and reads the player
slot's clips. Smoke test (title, no player): `site tick-step-ramp-decrement ok VA 0x0052EA13
9C 72 5B 00 -> E0 79 5B 00`, `patches: 10 applied`, `fp:` lines at 1/s, normal exit, save
unchanged.

### Owner run with 0.9.6 (2026-11-29 17:35-17:37)

Apartment, 60 Hz, F7 to 30 Hz at frame 3974, back at 4847. `fp:` lines while walking (verbatim
samples, timestamps cut):

```
fp: 60 Hz steps 0, eye-y peaks 3, eye-y range 5.993; player slot -1 works +1B4 00000000 -, +1B8 00000000 -, model 00000000 - (clip-s per s/step)
fp: 60 Hz steps 0, eye-y peaks 4, eye-y range 5.992; player slot -1 ...
fp: 30 Hz steps 0, eye-y peaks 1, eye-y range 5.971; player slot -1 ...
fp: 30 Hz steps 0, eye-y peaks 2, eye-y range 5.990; player slot -1 ...
```

| | 60 Hz | 30 Hz |
|---|---|---|
| eye-y peaks per second while walking | 2–4, mostly 3 (24 s) | 1–2, mean ≈ 1.5 (29 s) |
| eye-y range per second | 5.98–6.00 | 5.95–6.00 |
| footstep latch edges (`0x010A1D60`/`61`) | 0 | 0 |
| slot with callback `0x534AE0` | none | none |

* **The first-person head bob is a camera oscillation at twice the frequency with the same
  amplitude** (a clean ±3.0 swing of the eye height `0xFD5AF4`). That is a phase advanced per
  tick, not a clip.
* **The third-person player path does not run in the apartment:** no slot has the callback
  `0x534AE0`, the footstep latches of `0x535760` never toggle, and the struct at `[0xFD5BA0]` is
  empty (0.9.5). The apartment footstep sound therefore has its own trigger, most likely tied to
  the same bob phase. `docs/re/FIRST-PERSON.md` §1 ("the apartment uses the generic
  `0x530130`/`0x534AE0` player path") does not hold at runtime.
* Writers of `0xFD5AC0` read statically so far (`0x4EF7C0`, `0x4EF7F0`, `0x4F2D90`, `0x4EFAE0`,
  `0x4F70B0`, `0x4EF500`) copy from `0xFD5B00`; `0xFD5B00` producers through `0x4F7080` include
  `0x4D2C30`, `0x5005E0`, `0x5007B0`, `0x4FFB90`, `0x5033C0` (outdoor camera, `DfltOutDoor`) and
  `0x503D60`. None of the decompiled ones has a periodic term; the producer is not found yet.

### DLL 0.9.7

`[debug] watch1/watch2` + `F6` log the instructions that write a watched address and their
callers. The test ini watches `0xFD5AF4` and `0xFD5B34`. Smoke test (title): `watch: armed (F6) on
00FD5AF4 00FD5B34, main thread 25672`, no hits on the title screen, normal exit, save unchanged.

### Owner run with 0.9.7 (2026-11-29 17:50-17:51): F6 watch

Armed while walking in the apartment for 13.6 s (verbatim):

```
watch: armed (F6) on 00FD5AF4 00FD5B34, main thread 20648
watch: 00FD5AF4 written at 00402056 (callers 004EF7CF 004EF9D2 004EFBA6): 815 times
watch: 00FD5B34 written at 00402056 (callers 004F7091 004FFBB8 00500D02): 815 times
```

815 writes in 13.6 s = one per 60 Hz tick. `0x402056` is the matrix copy; `0xFD5AC0` is filled
from `0xFD5B00` by `0x4EF7C0`; `0xFD5B00` by `0x4F7080` from `0x4FFB90`, called from `0x500C10`
(the first-person camera update). The chain:

* `0x500C10` → `0x5009D0`: eye height `-300 + 3.0 × f` (walking) or `1.5 × f` (sneaking), with
  `f = 0x4FFC40()`; `-300` when standing.
* `0x4FFC40`: `phase 0x01083544 += |speed| × 0.004 × (1.3 forward | 2.2222 back) × 0.20943952`
  per tick (`0x4FFCDB FMUL [0x5BF7A4]`), wrap at ±π with **SE `0x9C51`** — the first-person
  footstep — then returns `sin(phase)`. The speed is the input magnitude (`0x010A1C00`/`08`), not
  a per-tick distance, so the phase step per tick is the same at 60 Hz: twice the bob frequency
  and twice the footsteps, same amplitude — exactly the 0.9.6 measurement (≈3 vs ≈1.5 peaks/s,
  range 6.0 both).

### DLL 0.9.8

`[tick] fp_bob = 1` points the FMUL at `0x5BD2F0` (`50 77 D6 3D` = π/30, read-only, 2 readers, no
writer). Expected: ≈1.5 eye-y peaks/s at 60 Hz, as at 30 Hz, and stock footstep cadence. Smoke test:
`site tick-fp-bob-phase ok VA 0x004FFCDD A4 F7 5B 00 -> F0 D2 5B 00`, `sites: 14/14 verified`,
`patches: 11 applied`, `clock: ... 16666 us`, normal exit, save unchanged.

### Owner run with 0.9.8 (2026-11-29 18:03-18:05)

Owner's note (translated): "Good job — now it is the same in both modes!" Log: `knobs: ...
step_ramp=1 fp_bob=1`, `patches: 11 applied`, F7 at frames 2904 and 3077, 10/10 sites each way,
normal exit, no warnings. `fp:` seconds while walking (eye-y range 5.5–6.5):

| | walking seconds | eye-y peaks per second |
|---|---|---|
| 60 Hz, 0.9.8 | 41 | **1.44** |
| 30 Hz, 0.9.8 | 5 | **1.40** |
| 60 Hz, 0.9.6 (before the fix) | 24 | ≈ 3 |

The first-person head bob and the apartment footstep (SE `0x9C51` on each phase wrap) now have the
stock cadence at 60 Hz. The bob amplitude is unchanged (range ≈ 6.0).

## Not validated / known limits

* The owner's checklist is partly run (window look, film grain); door fade, combat and a stock
  route A/B are open.
* The turn step (`0x52D863`/`0x5345A9`) is not fixed. Mover liveness is a runtime question; the
  12.2 % route delta may remain.
* RNG, audio triggers, cutscenes and the remaining tick-counted sites are not re-timed yet.
* `[tick] gates` needs `fps_global = 60`; `[tick] fade` is loop-level and also applies to the item-07
  split.
* The `match_dt` key is retained as a legacy alias; a config that sets it to 1 overrides the
  strategy-A intent and patches the shared 1/30 constant.
* Telemetry should be kept on for the first run: the `period_us`/`dt_used` columns and one MARK
  around the route give the objective side of the checklist.
