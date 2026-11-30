# First person vs third person: static map (2026-11-29)

Status: **research in progress.** Build 0.9.5 has third-person walk/jog wall-clock correct at 60 Hz,
but first-person (apartment) head bob and footstep sound still run ~2x; the interaction eye, low-HP
bar, window knock and Eileen's dialogue also run ~2x. A first static conclusion: the 0.9.4
`step_ramp` site is **broken by construction** (§2.2), so that run cannot be used to judge the
ramp hypothesis. This file records what is proven about the first-person path and what remains. It
is a companion to `docs/re/TICK-RATE.md`; no site here is in `data/sites.json` yet.

## 1. The split is scene/state driven, not a single engine switch

`DAT_00FD5A90` (scene) and `DAT_00FD5A94` (subscene) select the gameplay path:

* `0x4F0AC0` is the scene **init**: reads `DAT_00FD5A90`, calls `0x4F7110(&0xFD5B90, scene,
  subscene)`, `0x52CA00(subscene)`, `0x4F40B0`, `0x5028C0`, then `0x62CDC4[scene]` if non-null.
* `0x4F0C50` is the per-frame gameplay update: `0x4F76C0`, then `0x62CDF8[scene]` if non-null, copies
  `0xFD5AF0..FC` to `0xFD6BA4..B0`, calls `0x4F06D0`, then `0x530130` (player interaction/state
  machine).
* Scene 7 is the apartment (the footstep code fires only on 7/0xC). It has init callback
  `0x4F5330` (`scene7_init`, small: `0x4F9FA0`, `0x4FA270`, `+0xFD5A94==4` handling) and **no**
  per-frame callback: `0x62CDF8[7]` is null. The apartment therefore uses the generic
  `0x530130`/`0x534AE0` player path.
* Outdoor scenes have per-frame callbacks (`0x62CDF8`: 2→`0x4FA810`, 3→`0x4F3A00`, 4→`0x4FBB80`,
  5→`0x4F03B0`, 6→`0x4F5290`, 8→`0x4F89B0`, 10→`0x4FA890`, 11→`0x4FA370`, 15→`0x4FA840`,
  20→`0x4F8A20`, 22→`0x4FA930`). These are the scene-specific update paths that make the outdoor
  (third-person) code look different.

This explains the "two engines" impression: same player struct, different scene update and camera
mode. It does **not** yet explain the 2x bob/sound.

## 2. The player struct and its two animation works

`0x00FD5BA0` is the player-pointer global; `0x52CD30`/`0x52D360` set it to `0x010A0F20` (two entries,
stride `0x420`). The fields proven so far:

| Offset | Meaning | Evidence |
|---|---|---|
| `+0x1B0` | draw object / model object passed to `entity_attachModel`; also the node owner used by `0x55C370`/`0x419E00` | `0x5346D0`, `0x534AE0` |
| `+0x1B4` | model clip work pointer = `[+0x1B0]+0xE0` | `0x5346D0`: `+0x1B4 = 0x55C3B0(+0x1B0)`; `0x55C3B0` returns `+0xE0` |
| `+0x1B8` | actor clip work pointer from `0x55B740` in `0x52E3C0`; **the work `0x52E980` sets the rate on** | `0x52E3C0` writes `[0x6D]`/`[0x6E]` = `+0x1B4`/`+0x1B8`; `0x52E980` reads `+0x1B8` |
| `+0x214` | player state | `0x530130`, `0x534AE0`, `0x5346D0` |
| `+0x244` | per-scene index used by `0x6959C8` rate tables | `0x52E980`, `0x5346D0` |
| `+0x3B8` | clip-rate state index into `0x694C0C` (stride 0x10) | `0x52E980` |
| `+0x3BC` | alternate-work switch; if non-zero `0x52E980` uses `0x55B760(+0x3C0,+0x3C4)` and sets two works | `0x52E980` |
| `+0x3D0` | per-step multiplier (~0.3), applied by `0x52E980` then zeroed | `0x52E980`, `0x535760` |
| `+0x3D4` | footstep slow-down divisor (set to 20.0), decremented 1.0/tick by `0x52E980` | `0x52E980`, `0x535760` |

`0x5346D0` is the player spawn/init: it attaches the model, stores `+0x1B4 = model work`, sets
`+0x214`/state fields, and calls `0x52E980`. `0x534AE0` is the per-tick player visual update:

```
0x534AE0:
  move params (0x52EEE0/0x52F260), mover (0x534590/0x534620), collision (0x5339D0)
  root/head matrix: 0x419E80(+0x1B0), 0x530C60 (bob smoother), 0x419E00(+0x1B0)
  0x52E980(player)      clip rate, step = rate × 0xED57DC
  0x535760(player)      footstep pose test + SE 0x9C4B + ramp +0x3D4=20/+0x3D0=0.3
  0x536BA0()            3D-audio pan/volume from camera matrix 0xFD5AC0 and player pos
  0x534590...           mover; 0x530C60/0x531BF0 bob smoothers
```

The head bob is the player model's root/head Y, not a camera oscillator: `0x530C60` smooths the
foot-plant value (`0x010A1B04 = 0.1·new + 0.9·old`), `0x534AE0` adds it to the root Y, and the model
pose comes from the clip. The footstep `0x535760` reads foot nodes `0x16`/`0x18` of `+0x1B0` through
`0x55C370`, so it too is pose-driven.

**Open (decisive):** does the model work `+0x1B4` advance with the same step as the actor work
`+0x1B8`? `0x52E980` sets `+0x1B8`; the model work `+0x1B4` is set by the spawn. If they are two
different works and the model work keeps a stale step (e.g. 256 at 60 Hz), the bob/foot bones run 2x
while the actor work is correct. The 0.9.5 `player:` log prints both candidates; compare the two
work addresses and the playhead advance. If they are the same address, the clip is correct and the
bob source is elsewhere.

### 2.1 The moving clip is the mixer slot, not the work `0x52E980` rates

The 2026-11-29 static pass resolved the two-work question and found a second, more important
mismatch:

| Address | Role | Evidence |
|---|---|---|
| `0x52E7A0` | live clip select: `+0x1B8 = +0x1B4 = 0x55C3B0(+0x1B0)` (the **root** work `[model+0xE0]`) | `0x52E967 MOV [ESI+0x1B8],EAX` after `0x52E948 CALL 0x55C3B0` |
| `0x52E3C0` | spawn clip select: sets `+0x1B4`/`+0x1B8` to the **slot** work `0x55B740(+0x3C0,+0x3C4)` | `0x52E450`/`0x52E727` |
| `0x55B140` | mixer init: `[model+0xE0]` is the **root** sgAnime work (`0x418D10`/`0x418E80`) | `0x55B172`/`0x55B17B`/`0x55B181` |
| `0x55B790` | slot allocator: installs the step callback `0x55AE70` at `[slot+0x74]` | `0x55B80C` |
| `0x55AE70` | slot per-tick step: `0x4184D0(slot+4)` / `0x419620(slot+0x48)` | `0x55AE88 CALL 0x4184D0` |
| `0x4184D0` | `work+0x34 += work+0x38` | body |
| `0x55B530` | mixer advance: runs the slot step, then copies slot→root through `0x419110` | `0x55B729 CALL 0x55C3B0`, `0x419110` |
| `0x52E980` | rates `+0x1B8` (the **root**), then `0x55B530(+0x3C0)` | `0x52EA8C`/`0x52EA99`, `0x52EAB2 CALL 0x55B530` |
| `0x419110` | copies nodes/pose slot→root; **does not copy** `+0x34`/`+0x38` | body |

So the per-tick advancing work is the **mixer slot**
`[[+0x3C0]+0x94+idx*4]+4`, and its step is set by `0x418D10` to `0xED57DC` (256 at 30 Hz, **128**
at 60 Hz = 0.5 clip frame/tick = 30 clip-fps). `0x52E980` applies the state rate, the `+0x3D0`
multiplier and the `+0x3D4` divisor to the **root**, not the slot; after `0x55B530` copies the
slot pose over the root, that rate has no path to the moving clip. Statically the **clip itself is
therefore wall-clock correct at 60 Hz**; a 2x bob/sound cannot be attributed to the clip from the
bytes alone. The 0.9.5 `player:` log is still the decisive runtime datum (which work is the slot,
and what `+0x34`/`+0x38` it has).

**If the runtime log shows the slot step 256 or a 2x playhead**, the fix is to apply the same
`rate` to the slot work after `0x52E980` computes it (candidate hook: at `0x52E980`'s return,
`0x55B740(+0x3C0,+0x3C4)` → `0x4180A0(slotWork, rate)`, plus the two blend children when
`+0x3BC != 0`). If the slot step is 128 and the playhead is 1.0 clip-s/s, the bob/sound is not the
clip and the camera/sound path is next.

### 2.2 The 0.9.4 `step_ramp` site is wrong by construction

`tick-step-ramp-decrement` (VA `0x52EA13`) repoints `FSUB dword ptr [0x5B729C]` (1.0f) to
`[0x5B72A0]`. The assertion in `data/sites.json` that `0x5B72A0` is a read-only **0.5f** is false:
the bytes at `0x5B72A0` are `00 00 80 41` = **16.0f** (`read_memory`). The ramp `+0x3D4` is set to
20.0 by `0x535760` and subtracts 16.0 per tick, so it reaches 4.0 and is clamped to 1.0 within two
ticks: the divide-by-divisor never applies. The 0.9.4 build therefore **removed** the apartment
slow-down instead of halving it, and its "head bob still faster" result cannot be used to judge
whether the ramp is the cause.

Correct fix: point the FSUB operand at a real 0.5f. There is no writable 0.5f at that address; use a
DLL-owned float (runtime operand patch) or a code cave with `FSUB [cave]`, and keep the static site
out of `data/sites.json` until the address is known at runtime. Do **not** trust the old 0.9.4
note.

**Impact, measured in ticks:** stock 30 Hz has `+0x3D4 = 20` and subtracts 1.0/tick, so the ramp
lasts 19 ticks = 0.633 s. At 60 Hz with the correct 1.0/tick it lasts 19 ticks = 0.317 s (the 0.9.3
behaviour: fast but not deleted). The 0.9.4 `16.0f` operand makes it 20→4→≤1 in **two** ticks
(0.033 s), so the clip runs at its unthrottled rate for virtually the whole step: the 0.9.4 build is
the **fastest** of the three, not a failed attempt at slowing down. Third person never executes
`0x53595D` (the ramp reset), which is exactly why its gait is right. This is the leading explanation
for the owner's "still faster" 0.9.4 report; it is not evidence that the clip advances 2×.

### 2.3 Which path carries the rate? Two static readings to reconcile

The sound pass and the clip pass agree on the ramp maths but differ on whether the rate reaches the
moving clip:

* the **sound** pass reads the footstep cadence as governed by the `+0x3D4` divisor in `0x52E980`;
* the **clip** pass reads `0x52E980` as rating the **root** work `+0x1B8`, while the per-tick
  advance is the **mixer slot** work and the slot keeps its default step 128 at 60 Hz.

Both can be true if the slot's default step is already the correct 30 clip-fps and the rate/ramp is
only meant to modulate it through a path not yet proven. The 0.9.5 `player:` log plus a count of
`0x9C4B` starts per second at 60 vs 30 settles it: if the steps/s are equal with the correct 0.5f,
the ramp is fixed; if the slot is still unmodulated, the slot-rate hook (§5.2) is needed.

## 3. Camera: the earlier `0x4F3000` lead is cutscene-only

The 0.9.4 note suspected `0x4F3000` → `0x010774F0` → `0x4EF7F0` → `0xFD5B00`/`0xFD5AC0`. That is a
**scripted `.4sh` cutscene** path: `0x4F3000`'s only caller is `0x4F30D0`, which reads a `.4sh` file
(`FUN_00509670`, `FUN_00568B80`, state machine 0..4). The gameplay camera is elsewhere.

Other camera paths and what they are:

| Address | What | Evidence |
|---|---|---|
| `0x4F0AC0` | scene init; `0x62CDC4[scene]` init callbacks | decompiled |
| `0x4F0C50` | per-frame; `0x62CDF8[scene]` then `0x530130` | decompiled |
| `0x4F2D90` | cutscene/frame camera: copies `0x010774F0` to `0xFD5B00`, clamps `0xFD5AF0..F8` by `0x010774B8`, `0x55BE90`/`0x55BDF0` | decompiled |
| `0x4F2BB0` | `.4sh` script camera/animation player | decompiled |
| `0x4F3000` | `.4sh` camera matrix producer (`node_buildWorldMatrix4x4` → `0x010774F0`) | only caller `0x4F30D0` |
| `0x54BE40` | camera builder from `[ESI+0x10..0x1C]` + default basis; FOV from `0x54F2E0`/`0x54EBE0`; `0x55BE90`/`0x55BE50`/`0x55BDF0` | decompiled |
| `0x54C190` | camera state machine calling `0x54BE40` (states 0/1/2/3/0xFF; sounds `0x4E6E`, `0xC618`) | decompiled |
| `0x4F70B0` | applies a camera matrix argument; only caller `0x4F53F0` (scene exit with `0x00611250`) | decompiled |
| `0x4EF500` | camera reset from default `0x00611250`; called from scene exit | decompiled |
| `0x4EF7C0` / `0x4EF7F0` | camera table entries (`0x62BC78`/`0x62BCB8`); apply `0xFD5AC0` / build from `0x010774F0` | decompiled |
| `0x55BDF0` → `0x429DF0(0x012E4160)` | rebuild view `0xF8D590`, projection `0xF8D510`, combined `0xF8D5D0` | known |
| `0x536BA0` | **3D audio** positioning from camera matrix `0xFD5AC0` + player pos; not a camera | decompiled |

**Open:** the actual first-person camera producer (likely one of `0x4D74E0`/`0x4D8450`/`0x4D87D0`,
which call `0x508930`/`0x508BC0` and `0x55BE90`/`0x55BE50`, or `0x54BE40`) and whether it reads the
player model's head/neck node. The `fp-camera` agent is mapping this.

### 3.1 Camera: the `0x4F3000` hypothesis is refuted

The static camera pass proved:

* The live camera can only move through **`0x55BE90`** (world matrix) and **`0x55BE50`** (FOV), and
  the view `0xF8D590` has exactly one writer, **`0x429DF0`** (via `0x41D1D0`). There is no other
  pose setter.
* `0x4F3000` is called only from `0x4F30D0` (`.4sh` script player); the matrix copy is gated by
  `0x010775C8`, whose only writer is `0x4F1A30`, called from the `.4sh` camera entities
  (`0x4D77B0`/`0x4D8000`). The `.4sh` timebase is `0x012E7C50 = 30.0/fps` (`0x5600B0`), advanced
  once per call (`0x560860`), so it is **fps-correct and cannot produce a 2× bob**. The earlier
  `0x4F3000`/`0x010774F0` lead is cutscene-only; `0x4F2D90` only applies static room clamps.
* The surviving per-tick camera candidates are `0x4D74E0`, `0x4D8450`, `0x4D87D0` (call
  `0x55BE90`/`0x55BE50` while their state != 0). Their matrices come from `0x508930`/`0x508BC0`,
  which are **look springs**, not phase oscillators: `DAT_01084BB8/BBC` accumulate look input
  (`0x4F86B0`/`0x4F8700`) ×0.015, clamp to ±0.06 rad, and multiply by 0.9 **once per call** with no
  `1/fps`. At 60 Hz they settle/re-centre twice as fast; a watch on `0x55BE90`'s matrix translation
  distinguishes a bob (oscillating Y) from a spring (monotonic settle).
* `0x530C60` (`0x010A1B04 = 0.1·new + 0.9·old`, no dt) smooths the **model Y**; `0x534AE0` adds it
  with `0x419E00`. It is per-tick and converges twice as fast at 60 Hz, but it is a smoother, not a
  periodic oscillator.

Runtime watch that settles the producer: breakpoint `0x55BE90`, log the return address and the
0x40-byte matrix translation for ~120 frames while walking in Room 302; also log
`0x010775DC` bit 0 (1 = a `.4sh` camera is active). If the translation oscillates in Y, the bob is
in the camera; if it is monotonic, the camera only springs and the bob is the model Y
(`0x530C60`) or the clip.

## 4. Audio and UI: what is pose-driven and what is tick-counted

**Footstep (pose-driven, no counter).** `0x535760` is an edge latch: foot node `0x16`/`0x18` world Y
vs the model root, threshold 9.0 (`0x41100000`, or 28.0 `0x41E00000` in states 5/6) and 9.0
(`0x5B7EF4`), latched at `0x010A1D60`/`0x010A1D61`. One SE per foot event:

| Address | SE | Condition |
|---|---|---|
| `0x53593E` | `0x9C4B` | apartment, state 0, map 7/0xC |
| `0x535A22` | `0x9C4F` | other maps (map 4, sub 1/0xB/0x15 + `0x4FB800`) |
| `0x5355A4`/`0x5355C9` | `0x695D68[surface]` | surface != 0, in `0x535540` |

After the step `0x53595D` sets `+0x3D4 = 20.0`, `0x53597A` sets `+0x3D0 = 0.3`; `0x52E980` divides
the rate by `+0x3D4` while >1 and subtracts 1.0/tick. The SE is one-shot (`0x56C9B0` →
`0x56EEA0(0x0F,...)`), not a looping handle; the `0x010A1Dxx` handles are `0x536BA0`'s ambient 3D
sources, not the step.

**UI/dialogue are not `frame & N`.** `0x013DC324` has only three readers (the two particle gates
and the melee spark, all patched), so the interaction eye, low-HP bar, window knock and subtitles
use per-object counters. Candidate per-tick counters found: `0x010A1E2C` (`0x53CB6F`),
`0x010A5020` (`0x544181`), `0x010A50F4`/`0x010A5620` (`0x547D6D`/`0x547D76`), `0x010A5840`
(`0x54F446`). The window-look shake `0x010A5880` (increment per tick vs random `0x5A..0xF0`) is
proven 2×; `0x50BE60` (eye/cursor HUD flicker) uses a `1/fps` term and is already correct. The
eye/HP/knock/subtitle ownership is still open; start from those `INC` sites and the message module
(`0x4D0190`, `0x4D0DB0`, `0x4EFB80`/`0x62BC64`), not from the frame counter.

## 5. Candidate fixes (not in `data/sites.json`)

1. **Fix `step_ramp` first.** The 0.9.4 site points at `16.0f`, not 0.5f (§2.2); the other agent's
   ramp result is invalid until this is corrected. Use a DLL-owned 0.5f (runtime operand patch) or a
   code cave; do not use `0x5B72A0`.
2. **Rate the advancing slot.** If the 0.9.5 log shows the slot step 256 or a 2x playhead, apply the
   rate computed by `0x52E980` to `0x55B740(+0x3C0,+0x3C4)` (and the two blend children when
   `+0x3BC != 0`) with `0x4180A0`, not only to `+0x1B8`. Cleanest as a hook at `0x52E980`'s return.
3. **If the clip is correct** (slot step 128, playhead 1.0 clip-s/s), the 2x bob must come from the
   camera path; the `fp-camera` pass is mapping the producer (`0x54BE40`/`0x54C190`, the `0x4D7x`
   camera modes, or another). Do not patch a camera constant until the producer and its node are
   proven.
4. **UI/dialogue** are separate per-object counters, not fixed by the player clip. Map the candidate
   `INC` sites first (`0x010A1E2C` at `0x53CB6F`, `0x010A5020` at `0x544181`, `0x010A50F4`/
   `0x010A5620` at `0x547D6D`/`0x547D76`, `0x010A5840` at `0x54F446`) before patching; a wrong
   counter changes a UI animation, not a cadence. The window-look shake `0x010A5880` is proven 2×:
   double its random threshold (`% 0x96 + 0x5A`) or halve the increment.
5. **Small first-person leftovers:** `0x53597A` sets `+0x3D0 = 0.3` for one tick; at 60 Hz that tick is
   16.7 ms instead of 33 ms (cosmetic). The footstep SEs are `0x9C4B` (`0x53593E`, apartment) and
   `0x9C4F` (`0x535A22`, other maps), plus the surface SE in `0x535540`; all are one-shot.
6. **Per-tick camera/pose smoothers**, if the runtime watch shows them active:
   `0x530C60` (model Y, add a `1/fps` term), `0x508930`/`0x508BC0` (look-spring `0.9` per call;
   change to `0.9^k` with `k = 30/fps`, or read `0x55AE50`). These are not site-table candidates
   without a DLL hook; they are per-call code.

## 6. Not proven / next anchors

* Which work the **drawn** pose comes from when both are live: `0x550C70` also steps `[obj+0xE0]`
  (object list `0x010A5910`), and it is not statically proven whether the player draw object is in
  that list or whether it runs before/after `0x52E980`'s copy. Needs runtime.
* The slot's actual step and playhead advance at 60 Hz (`0xED57DC` is 0 in the static image; set at
  boot). The 0.9.5 `player:` log settles it.
* Whether the rate/ramp reaches the slot at all, or only the root; §2.3. The corrected 0.5f plus
  `0x9C4B` steps/s at 30 vs 60 settles it.
* Whether the apartment camera is `0x54BE40`/`0x54C190`, the `0x4D7x` camera modes, or another path,
  and what node it reads. Runtime breakpoint on `0x55BE90` names the live producer.
* The exact ownership of the interaction eye, HP bar, window knock and subtitle counters.
* Whether `[player+0]` gates `0x52E3C0` so `+0x1B8` is the slot or the root at spawn; runtime.
