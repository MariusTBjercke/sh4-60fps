# Running the simulation at 60 Hz (strategy A)

Status: first RE pass complete 2026-11-29; the first build is **0.9.0** (see
`docs/validation/09-tick60-first-build-2026-11-29.md`). This file is the knowledge base for the
*alternative* to `docs/architecture/INTERPOLATION.md`: instead of drawing a 30 Hz simulation more
often, raise the tick itself (60 Hz first, higher later) and re-time everything that counts ticks.
It records what the engine assumes about the tick, what the existing four knobs already fix, and
what has to be changed per site.

Build: GOG 1.0.0.1, PE32, image base `0x00400000`, sha256
`1f846769…6833`. Re-verify any byte claim with `tools/verify-sites.py` before relying on it.

## 1. The model

One loop iteration is one tick, and that tick also draws and presents:

```
0x414A50 main loop
  message pump + deadline wait          0x414F37 … 0x41503A
  BeginScene (device slot 34)           0x4150B0/0x4150C0
  input + per-frame housekeeping        0x4150CE … 0x4150DD
  tick: 0x42D1A0 → state handler
                   frame counter 0x013DC324 += 1
                   entity updates 0x553850(0)
  post-tick frame work                  0x4EFBC0
  fade state machine                    0x415110 … 0x4151BD
  present: 0x55ABF0 (EndScene, Present, Clear)
  deadline += period                    0x415202
```

The period is computed once, before the loop: `QueryPerformanceFrequency / 30`
(`0x414EF9`–`0x414F0E`, `PUSH 0x1E` at `0x414EFA`). The loop starts at `0x414F61` and jumps back
from `0x415278`; everything before `0x414F61` is one-time setup. That matters below: some functions
the earlier notes called “per frame” are actually initialisation.

The engine mixes four time sources:

| Source | Address | Semantics |
|---|---|---|
| `1 / fps` | `0x55AE60` | `FILD [0x5D5248]` then `FDIVR 1.0`, returned on the x87 stack; ≥ 260 call sites |
| raw fps | `0x55AE50` | `return 0x5D5248` |
| hard-coded 1/30 | `0x5B7E80`, inline at `0x4116BB` | ~66 readers; mostly a **reference frame duration** (`fps × 1/30 × N`), but also 2 true deltas, 5 seconds→ticks conversions and 6 non-time uses. See §2.1 — the global patch is **not** safe. |
| tick counters | `0x013DC324`, per-object counters | `(frame & N)`, countdowns, thresholds |

`fps` is written once in graphics init (`0x403169`), and the scheduler period is changed separately
(`0x414EFB`). The existing `match_dt` knob also patches the shared 1/30 float to 1/60 — that is the
part §2.1 shows is wrong. The **correct** starting point for strategy A is:

```
period = QPF / 60      present 60 iterations/s
fps    = 60            dt = 1/60
1/30   = 1/30          leave the reference constant alone
anim   = 60.0f         two separate pushes (§3.1)
```

The owner's item-03 / first-A-B run used the old combination with `1/30 = 1/60`; its symptom list
is the mix described at the end of §2.1, not a clean 60 Hz baseline.

## 2. What the knob combination already makes wall-clock correct

* **`x += speed * dt`** — every caller that multiplies by `FUN_0055AE60` is correct when fps is 60.
* **Timeouts written as `fps * N`** — correct, because fps doubles and the tick count doubles.
  Example: the intro-movie player's 5-second timeout, `0x517240` (`iVar1 = fps; 0x0108ECA4 =
  fps*5 + 1 + fps`) and `0x515910`.
* **Self-compensating fps formulas** — `0x515A10` computes
  `sin(i * 2π / (fps * 0.033333335 * 32))` where `i` is the movie player's own per-tick frame
  counter (`[object+0x14]`). Both the phase and the divisor double at 60 Hz, so the wall-clock
  flicker period stays ≈ 1.0667 s. The earlier note that this “changes period” is wrong unless the
  increment of `+0x14` turns out not to be per tick. **Status: likely correct, increment not yet
  proven.**
* **Presentation** — the camera/view/projection pipeline has no dt of its own; it is rebuilt per
  frame from the live camera object (see §4).

### 2.1 The 1/30 constant is overloaded — do not patch it globally

This is a correction to the original time-base model and it changes the implementation plan. The
float `0.033333335` at `0x5B7E80` is **not** “the frame delta”. The readers split into five
incompatible jobs:

| Class | Reads | Idiom | Correct at 60 Hz with `c = 1/30`? | If `c` is patched to 1/60 |
|---|---|---|---|---|
| Reference frame duration | 48 | `fps × c × N` (converts N 30 Hz frames to current ticks) | **Yes.** `fps=60`, `c=1/30` → `2N` ticks = `N/30` s | **No.** `N` ticks = `N/60` s — every timer halves |
| Seconds→ticks | 5 | `fps × (fps × c)` | **No.** 1 s becomes 2 s | **Yes.** 1 s stays 1 s |
| True delta | 2 | `x += v × c` | **No.** doubles | **Yes.** correct |
| Second-denominated | 5 | compares a frame count against `dt = 1/fps` | **Yes** | **No** — 2× fast |
| Not time | 6 | grid spacing, rows, fractions, curve terms | **Yes** | **No** — visual corruption |

Counts from the 2026-11-29 census. Examples that prove each class:

* **Reference duration** — `0x515C40`: `ROUND(fps * 0.033333335 * 8.0)` is an 8-frame budget.
  At 30 fps it is 8 ticks (0.267 s); at 60 fps with `c=1/30` it is 16 ticks (0.267 s, correct);
  with `c=1/60` it is 8 ticks (0.133 s, half). The same shape covers the 21 intro-movie fade reads,
  the 8 chunk-animator reads, the 18 timeline predicates (`0x527E50`–`0x528774`) and
  `0x50A8D9`.
* **Seconds→ticks** — `0x518E30` (state-4 fade/loader): `0x519071` computes
  `fVar1 = 2 × fps × fps × 0.033333335` and compares a per-tick counter against it. At 30 fps it is
  60 ticks = 2 s; at 60 fps with `c=1/30` it is 240 ticks = 4 s; with `c=1/60` it is 120 ticks = 2 s.
  Only this class needs 1/60.
* **True delta** — `0x534590`: `*(float *)(obj+0x84) = param[2] * 0.033333335 + *(float *)(obj+0x84)`
  (an orbit phase). At 60 fps with `c=1/30` the phase advances twice as fast; with `c=1/60` it is
  correct. `0x534620` is the sibling.
* **Not time** — `0x567040` (film grain): the effect builds a 30 × 40 grid of quads; the row step is
  `height × 0.033333335` and the column step is `width × 0.025`. With 30 rows, `1/30` of the height
  per row is exactly full-screen. Patch the constant to 1/60 and the grid covers only **half the
  screen height** — the exact Q16 symptom. The film grain was a *patch artifact*, not a 60 Hz
  tick-rate bug. `0x567040` is `FUN_00567040`, called with mode 1 for the full screen.

Two addresses that were misclassified in the original item-03 table:

* `0x4116BB` is **not** a frame constant. `0x411600` calls `QueryPerformanceFrequency`; on success it
  stores `1/QPF` at `[ESI+0x7DC560]` (`0x411692 FILD qword [EDI]; FDIVR 1.0; FSTP`), and only the
  **failure** branch writes `0x3D088889`. Patching it is harmless and pointless; QPF never fails.
* `0x614FF0` is the derived `1/(fps × scale)` written by `0x45E830` and read by `0x45E890`; it is
  recomputed from fps at runtime. No patch is needed.

**Consequence for the implementation:** keep `0x5B7E80` at `1/30`. Do **not** use the existing
`match_dt` knob (which patches it to 1/60) as part of strategy A. Fix the 2 delta readers and the 5
seconds→ticks readers **locally**, and fix the animation timebase separately (§3.1). The old 60 Hz
A/B was run with `match_dt=1`, so its symptom list is a mix of three causes: the film grain came
from the 1/30 patch, the double footsteps/head bob from the animation timebase, and the window crash
from the tick rate itself.


## 3. What it does not fix

Everything below is denominated in ticks, not seconds, or is a per-tick side effect. This is the
actual cost of strategy A.

| Area | What happens at 60 Hz with dt matched | Status |
|---|---|---|
| Loop fade | `0xED5770 += 4` per tick until `0x80`: 32 ticks = 1.067 s at 30 Hz, 0.533 s at 60 Hz. State 3 then runs the subsystem resets. | Proven (`0x41513C`–`0x415152`) |
| Entity gates | `0x53C250` runs the `(frame & 3)` block 15×/s instead of 7.5×/s and the `(frame & 0x1F)` block 1.875×/s instead of 0.9375×/s. Both blocks are particle spawners (`0x430A40`, `0x4304F0`), not footsteps. | Gate and effect proven |
| Player movement | Walk is wall-clock correct: `0x52EEE0` ends `p[0] = (1/fps) × stick × 30.0` (`0x52F222`–`0x52F233`), so the per-tick step halves at 60 Hz. Turn is not: mover B (`0x52D710`) adds `turn_axis × 1/15` per tick from the frozen `0x5B7E88` (`0x52D863`), so the heading rate doubles. Two turnarounds save 1.57–1.96 s, matching the measured 1.77 s (12.2 %). Mover A (`0x534590`) uses the shared `0x5B7E80`: it was correct in the old `match_dt=1` run but needs a local 1/60 operand patch under the new “keep 1/30” plan. | **Likely answered (Q17)**; liveness needs runtime |
| Head bob / footsteps | Both are **pose-driven**, not tick-gated. Footsteps fire in `0x535760` when the walk clip's foot bone (node 0x16 / 0x18) crosses the ground threshold (9.0 / 28.0), edge-latched at `0x010A1D60` / `0x010A1D61`, and play SE `0x9C4B`; there is no counter or `frame & N`. The eye bob is the animated body, not a camera oscillator. Both run 2× only because the clip does; the animation timebase fix (§3.1) fixes them. Two per-tick smoothers (`0x530C60` 0.1/0.9, `0x531BF0` foot-plant accumulation) converge 2×; minor. | **Proven (Q10)** |
| Animation | The clip player advances **one clip frame per tick** through its own timebase, independent of the fps global: at 30 Hz `0x00ED57DC = 256` and `0x4192A0` adds it to the playhead once per tick with no clock. At 60 Hz every clip and every animation event runs 2×. | **Proven (Q4)**; fix candidate in §3.1 |
| RNG | Every per-tick `rand()` (wrapper `0x4215D0`) draws twice as many values per second; the LCG state is in TLS and the sequence diverges, so AI/hit/spawn outcomes can change. | Inventory done (Q19); policy open |
| Audio | Engine playback is QPC-based; emission is tick-based. Delayed SE counters (e.g. `0x4D3E40`) halve, and the 4-source driver drops a 5th simultaneous trigger. The footstep path is known: `0x535760` → `0x56C9B0(0x9C4B)`; the door/ambience path is open. | Engine proven; footstep known (Q20) |
| Scripts / cutscenes | The eight state handlers are poll/flag machines, not tick counters. The gameplay event system is `0x4EFB80` with a 16-entry phase table at `0x62BC64`; scene boot is phases 1–3. One raw-tick wait is proven: `0x5278C0` `CMP ECX,0x80` (4.27 s at 30 Hz, 2.13 s at 60). The intro-movie player is fps-aware. No generic bytecode VM was found. | Partially mapped; one confirmed raw-tick wait |
| Window view | The shared tail at `0x54FCB1` calls `0x55C650` with the never-initialised `[ESP+0xC]`. State 3 is terminal (“pull-back finished”), so every later tick takes the bad path; the 60 Hz tick just reaches state 3 sooner. Fix candidate: `0x54FCB1` `8B 74 24 0C` → `31 F6 90 90` (NULL is a harmless no-op because `0x55C650` returns on a null pointer). | **Proven; fix candidate** |
| Film grain | **Patch artifact, not a tick-rate effect.** `0x567040` builds a 30 × 40 quad grid with a row step of `height × 0.033333335`; patching the constant to 1/60 covers only half the height. Keeping 1/30 fixes it. | **Proven (Q16)** |
| 15 Hz loop branch | `0x4151D9` doubles the next period when `0x6E7DAC != 0 && 0xECB324 != 0`. Every absolute write to `0xECB324` in this exe stores **0** (`0x4EF9C1`, `0x4EFA28`, `0x4F3514`), so the branch appears unreachable. It is **not** a confirmed 15 fps cutscene cap. | Likely dead; do not build a policy on it |

### 3.1 Animation time base (Q4 answered, 2026-11-29)

This is the largest single finding of the reconnaissance: the animation clock is **not** the fps
global and is **not** touched by any of the four existing knobs. The game's clip player is a small
fixed-point library:

| Address | Function | Evidence |
|---|---|---|
| `0x417DF0` | `sgAnimeSetTimeBase(fps)` | `0x417E29 FST [0xED57D8]` = `1.0 / param`; `0x417E2F FMUL [0x5B7884]` (7680.0f); `0x417E35 CALL 0x575E30` (ftol); `0x417E3A MOV [0xED57DC], EAX`. With 30.0f the result is **256**; with 60.0f it is **128**. Only two callers exist. |
| `0x4192A0` | `sgAnimeStep(work)` | `0x4192B5 MOV EAX,[ESI+0x38]` (step); `0x4192BA MOV EDX,[ESI+0x34]` (playhead); `0x4192BD ADD EDX,EAX`; `0x4192C6 MOV [ESI+0x34],EDX`. No dt, no fps read. |
| `0x4180A0` | `sgAnimeSetRate(work, frames)` | `0x4180A9 FILD [0xED57DC]`; `0x4180AF FMUL [ESP+0xC]`; `0x4180B3 CALL 0x575E30`; `0x4180B8 MOV [ESI+0x38],EAX`. The `1.0` passed by callers means "1/30 s of clip", not one frame. |
| `0x418D10` | `sgAnimeSetPlayData(work, clip)` | Writes playhead `+0x34` and the default step from `0x00ED57DC`. |
| `0x418E80` | `sgAnimeUpdate(work)` | Evaluates the pose at the current playhead; `0x418570` samples keyframes (`time >> 8` = key index, fraction from the remainder). |
| `0x44ECD0` | actor animation controller | Event block at `[obj+0x18]`: 4-byte entries `{u16 frame, u8 type, u8 arg}`; fires when the playhead crosses the frame, direction-aware. Footsteps and other animation events therefore follow the clip, not the tick count. |

The timebase is set from two 30.0f literals, both `PUSH 0x41F00000`:

| Site | Bytes | Meaning |
|---|---|---|
| `0x414E09` | `68 00 00 F0 41` | loop start-up: `PUSH 30.0f; CALL 0x417DF0` |
| `0x418C9C` | `68 00 00 F0 41` | `sgAnimeInit` (`0x418C90`): same, re-initialises the timebase whenever the model system inits |

**Candidate fix:** patch both 4-byte immediates from `0x41F00000` (30.0f) to `0x42700000` (60.0f)
when the tick rate is 60, i.e. bytes `00 00 F0 41` → `00 00 70 42` at `0x414E0A` and `0x418C9D`.
Both are needed: `0x418C90` can run again and would otherwise reset the timebase to 30. The patch
must be tied to the tick rate, because at 30 Hz a 60.0f timebase would halve all animation speed.
When implemented it becomes one knob (e.g. `[time] anim_fps = 60`, or an automatic part of
`match_dt`) and two rows in `data/sites.json` with a masked signature; verify with
`python tools\verify-sites.py --search` before the first test build.

Consequences:

* Footsteps, head bob and every animation event that ran at double cadence in the owner's 60 Hz run
  are explained by this one timebase. The footstep trigger `0x535760` is a **pose test** (foot bone
  vs root, edge latch, SE `0x9C4B`), and there is no camera bob oscillator; both follow the clip.
  Only two per-tick smoothers (`0x530C60`, `0x531BF0`) converge 2× and are cosmetic.
* The `0x545160` action state machine is **not** the clip player: it compares `dt`-scaled action
  time against float windows at `PTR_DAT_00696CF0` (+0x08…+0x28) and is wall-clock-correct at 60 Hz.
  Do not blanket-retime it.
* `0x4EC610` (a door-peek camera controller) is a mixed case: its angle step uses the patched 1/30
  constant, but its `+0x220` field is a 30.0f tick window and its `+0x224` speed ramps by ±0.05 per
  tick. It will run ~2× at 60 Hz until re-timed. Lower priority than the animation timebase.
  Status: `0x4EC610` semantics and callers are not fully identified.



## 4. Corrections to earlier notes (verified 2026-11-29)

These change the hook points for the presentation work as well as for strategy A.

* **`0x42A0D0` is one-time setup, not per-frame camera.** Its only caller is `0x414DF5`, before the
  loop starts. It builds a stack camera from the default template `0x00611250`, sets the viewport
  block at `0x00F8D1E0`, and calls `0x429DF0` once.
* **The live camera object is `0x012E3E30`; `0x012E4160` is a pointer to it.**
  `0x55BDB6` sets `0x012E4160 = &0x012E3E30` and is called once from `0x5A9360`.
  `0x55BDF0` is the real per-frame camera update: `0x429DF0(0x012E4160)` copies the view
  `+0xE0` to `0xF8D590`, rebuilds the projection `0xF8D510`, and combines to `0xF8D5D0`.
  `0x55BDF0` is called from table-driven camera callbacks (`0x4EF7C0`, `0x4EF7F0`, `0x4F2D90`,
  `0x54BE40`, `0x4F70B0`). A camera hook for item 07 should sit at `0x429DF0`/`0x55BDF0`, not at
  `0x42A0D0`.
* **`0x41D620` is a viewport/render block, not camera state.** It fills a 0xA0-byte block that is
  copied to `0x00F8D1E0` (fields: 2048×2048 extent, 512×448 size, 0x40, 0xFFFFFF, flag 2). It does
  not touch the view matrix.
* **The 15 Hz branch is dead in this build** (see the table row above). `0xECB218` itself is only
  touched by the loop, but the condition that sets it is never satisfied.
* **The intro-movie player is fps-aware.** `0x516940` is the movie state machine (states 0–6,
  10 × 0xB0 chunks); `0x5173E0` is its per-tick render/update; `0x515910` and `0x517240` use
  `fps * 5` timeouts. `0x515A10` is the 10-light flicker formula described in §2. This is the
  dshow/video path, not the gameplay cutscene path.

## 5. Implementation options

Strategy A is not one patch; it is a rate-compensation layer plus a per-site inventory. The options,
in order of increasing ambition:

1. **Straight 60 Hz plus per-site re-timing.** Set the scheduler period to 60, fps to 60, **keep**
   the shared 1/30 constant, patch the animation timebase to 60, and fix the confirmed tick-counted
   sites one at a time (fade, entity gates, window tail, turn step, then RNG/audio/script as they
   are found). One ini key per fix so an A/B changes exactly one thing. This is the recommended
   first target and the only one the current evidence supports.
2. **A tick-scale helper.** Introduce `tick_scale = fps / 30` in the DLL and patch thresholds/masks
   as `original * tick_scale` where the pattern is regular (e.g. `& 3` → `& 7`, `& 0x1F` → `& 0x3F`,
   `counter >= N` → `>= N*2`). This is *not* a global switch: each site still needs a decision,
   because some counters index data rather than measure time.
3. **A virtual 30 Hz counter.** Make `0x013DC324` (or a copy) advance every other tick and leave the
   rest of the engine on the virtual counter. Attractive because it fixes every `frame & N` gate at
   once, but dangerous: a reader that expects a new value every tick (unique id, animation phase,
   random seed) would break. Only viable after the reader list is complete.
4. **Higher than 60 Hz.** Two sub-options: (a) run the simulation at the display rate and scale the
   same inventory by `rate/30`; (b) keep the simulation at 60 and interpolate the remaining
   presentation frames (a hybrid of A and B). Decide after 60 Hz is stable; do not generalize the
   knob math before the 60 Hz inventory is closed.

There is no draw-only pass to lean on: the entity update and its `entity_drawModel` call happen in
the same callback (`Q18`), so raising the tick is the only way to get *new* content at 60 Hz without
record/replay.

### 5.1 Candidate sites (rows 1–7 implemented in 0.9.0)

Everything below was re-read from the installed build in this session. A row is a *candidate*, not
a shipped patch: it becomes a site only when the implementation item adds it to `data/sites.json`
and `tools/verify-sites.py --search` finds it.

| # | Site | Original → patched | Fix | Gate / note |
|---|---|---|---|---|
| 1 | `0x414E0A` | `00 00 F0 41` → `00 00 70 42` | animation timebase 30.0f → 60.0f at boot | tie to the tick rate; §3.1 |
| 2 | `0x418C9D` | `00 00 F0 41` → `00 00 70 42` | same on `sgAnimeInit` | both pushes are needed |
| 3 | `0x54FCB1` | `8B 74 24 0C` → `31 F6 90 90` | window-view crash: both uninitialised tail calls become a null call | safe at 30 Hz; new `[fixes] window_look` knob |
| 4 | `0x41514A` | `04` → `02` | loop fade `0xED5770 += 4/2` (32 ticks at 30 → 64 ticks at 60, same 1.067 s) | presentation only |
| 5 | `0x53C57D` | `03` → `07` | `(frame & 3)` particle gate becomes `& 7` (7.5 Hz kept) | effect spawner `0x430A40` |
| 6 | `0x53C664` | `1F` → `3F` | `(frame & 0x1F)` particle gate becomes `& 0x3F` | effect spawner `0x4304F0` |
| 7 | `0x5455BD` | `03` → `07` | melee-hit spark gate in `0x545160` becomes `& 7` | gameplay-visible |
| 8 | `0x5B7E80` | **do not patch** | keep the 1/30 reference duration | strategy A sets `[time] legacy_130 = 0`; §2.1 |
| 9 | `0x4116BB` | no-op | QPF-failure fallback, never executed with a working QPF | under `legacy_130`, left off; §2.1 |
| 10 | `0x534590`, `0x534620` | pending | the 2 true delta readers need a local 1/60 | needs a DLL-owned 1/60 float and an operand patch; exact bytes TBD |
| 11 | `0x518E30` case 3 | pending | the 5 seconds→ticks reads need a local 1/60 | state-4 fade/loader; exact patch TBD |
| 12 | tick-counted side effects | pending | `0x537C30` `*0.998` per tick, `0x53A8D0` (the item wear it triggers uses 1/fps; its floor of 0.01 per tick is `[tick] medallion`), `0x4D3E40` delay counters, `0x4EC610` 30-tick window and ±0.05 ramp | each needs its own policy; §3 |
| 13 | RNG | policy | per-tick LCG draws double and diverge | advance the LCG per tick index, or gate the draws; design pending |
| 14 | window-look counter | pending | `0x010A5880++` vs random `0x5A..0xF0` threshold; the shake schedule runs 2× | crash is fixed by #3; this is the visual rate |
| 15 | `0x527975` | `81 F9 80 00 00 00` → `81 F9 00 01 00 00` | scene-boot stage 2 hold `CMP ECX,0x80` → `0x100` (4.27 s kept at 60 Hz) | state 3 loader; safe at 30 Hz only if gated |
| 16 | `0x52D865` (mover B) / `0x5345A9` (mover A) | `88 7E 5B 00` → VA of a DLL-owned 1/30 float; mover A's operand `80 7E 5B 00` → a 1/60 float | turn step `1/15` (B) or `1/30` (A) per tick corrected for 60 Hz | patch only the live mover; do **not** patch the global `0x5B7E88` (13 readers) or `0x5B7E80` (66 readers) |
| 17 | `0x534620` (mover A state 2) | pending | speed burst `9.099999`/tick gated by `0.9 < p[0]`; at 60 Hz `p[0]` halves and the gate is unreachable | only if mover A is live; needs disassembly |

Rows 1–7 are implemented in build 0.9.0 (see
`docs/validation/09-tick60-first-build-2026-11-29.md`): 12 sites, `verify-sites.py` 12/12 by RVA and
by masked signature, 9 applied on the strategy-A ini and 3 disabled (the interp diagnostic and the
two legacy 1/30 constants). Rows 10–14 and 17 remain the work after the first in-game run: they need
a code-level policy, not a constant flip.

**First build (implemented):** rows 1–2 (animation timebase), 3 (window tail), 4–7 (fade and effect
gates), with the scheduler at 60, `fps_global = 60`, `1/30` untouched, and `match_dt` **not**
patching the constant. The strategy-A ini is in the validation file. The turn step (row 16) and the
mover liveness check come after the first checklist, not in 0.9.0.

### 5.2 Health, damage and the old 60 fps reports (2026-11-30)

The earlier 60 fps mods were reported to stop Henry from moving in attack stance and to make the
final boss unbeatable (`docs/re/PRIOR-ART.md`). Code read of the health path on this build:

* **Player HP** is the float `0x010A0F28` (player struct `0x010A0F20`, stride `0x420`; max at
  `+0x2C`). The HUD reads it in `0x4EF880` → `0x50E010`.
* **Damage** `0x52D0B0(player, amount)`: `hp -= (rand × 0.2 + 0.9) / defence × amount`. Callers:
  enemy hits `0x53E550` (one per hit), `0x53E9F0`, `0x53ED20`, script damage `0x450A70`, and the
  haunting path in `0x539030`.
* **Haunting / ghost drain** (`0x539030`): the influence `0x539920` sums `strength × dt` per source.
  Time near a source accumulates in `0x010A1E90` (`+= dt`). Every 5 s it deals
  `fps × influence × 5` (cap 50). `fps × dt = 1`, so the drain is the same at 30 and 60 Hz.
  **Correct, no fix.**
* **Damage zones** `0x53F4E0`: the sum of the zone damages around the player, applied every tick at
  `0x539281`, so it would double at 60 Hz. But the zone count `0x010A3350` is only ever cleared
  (`0x53E3E0`, `0x53E3F0`), and no instruction writes the zone table `0x010A33C0`. The system looks
  unused on PC. Not patched.
* **Healing** is dt-based: the heal pool at `+0x38` (`0x52DE20`, `0x534AE0`: `hp += dt`,
  `pool -= dt`) and the room regeneration `0x52D400` (`dt × factor`). Items (`0x52D210`,
  `0x52D290`) are one-shot. **Correct.**
* **Row 17 confirmed and fixed:** `0x534620` (player state `+0x214 == 2`, weapon ready) gates on
  `p[0] > 0.9`, and `0x52EEE0` ends with `p[0] = stick × 1/fps × 30`, so p[0] is a per-tick step
  and a full key gives 0.5 at 60 Hz. This is the old "cannot move in attack stance" bug. It is fixed
  by `[tick] move` (seven sites, including the walk-animation gate `0x53CA17`). Evidence:
  `docs/validation/09-stance-2026-11-30.md`.
* **Still tick-counted (cosmetic):** the player's breathing value `+0x14` in `0x537C30` decays
  `× 0.998` per tick below 60. The idle counter `+0x18` switches to an idle variant after `0x21D`
  ticks (18 s at 30 Hz, 9 s at 60 Hz) and rolls `rand % 27` per tick. Not patched yet.
* **Final boss (2026-12-05, played):** owner-tested at 60 and 30 Hz after the crash fix; Eileen's walk keeps its 30 Hz timing
  (`docs/validation/12-last-fight-2026-12-05.md`).
* **Final boss (2026-12-05, read only):** world 9 scene 2 places Walter (enemy type 16, update `0x4A4D60`) twice, the rotating parts and
  Eileen; Walter's timers are per second and one per-tick roll was fixed (`docs/validation/12-final-fight-2026-12-05.md`). What broke the
  old patches is still not known. Earlier note: the final boss logic (the other old 60 fps report). It needs a save close to
  the end or a separate RE pass.

## 6. Test protocol for a 60 Hz simulation build

The existing in-game protocol still applies; add the tick-specific checks:

* **Fade**: a door/room transition should take the same wall-clock time and look the same; compare
  a 30 Hz and a 60 Hz capture.
* **Gait**: record the footstep audio on the same route at both rates; intervals must match.
  Head bob should have the same period, not half.
* **Movement**: the measured route must stay within ±3 % of the 30 Hz baseline (Q17).
* **Window look**: two consecutive looks; no crash, same camera timing (Q15).
* **Animation**: an idle loop and a walk cycle at both rates; same wall-clock cycle length, no
  double-speed playback (Q4).
* **Combat and cutscene**: one enemy encounter and one scripted sequence; hit windows and waits
  must not halve.
* **Audio**: footstep/attack/door triggers on the same wall-clock schedule; no “slightly late”.
* **Film grain**: with `0x5B7E80` kept at 1/30, the grain must be full-screen at 60 Hz; if it is
  half-screen, the old `match_dt` constant patch is still active (§2.1, Q16).
* Telemetry: log the frame counter, `period_us`, `dt_used`, and one counter per patched site so the
  rate compensation is visible in the CSV, not only in the image.

## 7. Open items

`docs/re/OPEN-QUESTIONS.md` holds the question numbers. State after the 2026-11-29 RE pass:

* Q4 — **answered**: animation has its own 30.0f timebase; see §3.1.
* Q15 — **mechanism answered, fix candidate ready**: `0x54FCB1` null call; see §3 and §5.1 #3.
  The window-look shake schedule (`0x010A5880` vs `0x010A5884`) still needs a policy.
* Q16 — **answered**: film grain was the global 1/30 patch, not the tick rate; see §2.1.
* Q10/Q17 — **both answered**: Q10 is pose-driven (footstep `0x535760`, no camera bob oscillator)
  and follows the animation timebase; Q17's route delta is the `1/15` turn step in mover B (§3),
  with mover liveness still a runtime check.
* Q19 RNG cadence — inventory done (per-tick LCG in TLS, seed 1), policy open.
* Q20 audio tick coupling — the engine is QPC-based; emission is tick-based; the footstep path is
  `0x535760` → `0x56C9B0(0x9C4B)` and follows the clip, the door/ambience path is still open.
* Q21 script/cutscene timing — being mapped.
* Q22 the remaining 1/30 readers — 2 true deltas and 5 seconds→ticks reads need local patches;
  exact bytes open.
* Q23 window-look visual rate — the crash is fixed by #3; the look schedule is still 2×. The
  knock jolt is fixed by `[tick] knock` (`docs/validation/10-knock-2026-12-01.md`).

Rows 1–7 are now sites in `data/sites.json` (12 total, all verified by RVA and by masked signature).
The remaining rows are still candidates; each becomes a site only when the implementation item adds
original bytes, patched bytes and a masked signature and `tools\verify-sites.py --search` finds it
once.
