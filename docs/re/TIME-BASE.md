# The 30 Hz time base

Everything the project does rests on this: Silent Hill 4's PC build runs one clock for simulation
and presentation, and that clock is a constant, not a measurement. This document is the narrative
version of `data/sites.json` plus the reasoning that decides which of the two strategies is worth
building.

Analysed 2026-11-25 on the GOG build (file version 1.0.0.1, sha256
`1f846769ebc68f953bbe29936f9475b6f9facdef19abdeb404cf71c358f26833`). All addresses are virtual
addresses in that build; image base is `0x00400000` and there is no ASLR.

> **Correction (2026-11-29).** The global `1/30 → 1/60` patch (`dt-const-rdata`, the `match_dt`
> knob) is **not safe** for a 60 Hz simulation. The float at `0x5B7E80` is a **reference 30 Hz
> frame duration** for 48 of its 66 readers (`fps × 1/30 × N`), a true delta for only 2, and a
> seconds→ticks converter for 5. Patching it globally breaks the 48 and causes the half-screen film
> grain (Q16). Keep it at 1/30 and patch the 2 delta and 5 seconds→ticks readers locally; the
> animation timebase is a **separate** knob (`0x414E09`/`0x418C9C`, Q4). The full taxonomy, the
> candidate sites and the strategy-A plan are in `docs/re/TICK-RATE.md` §2.1 and §3.1.

## 1. The loop

`FUN_00414a50` at `0x414A50` is the only main loop. Reconstructed:

```c
freq_ok = QueryPerformanceFrequency(&qpf);        // 0x414EE3, qpf at 0x13DC398
if (!freq_ok) { tick_ms = timeGetTime(); hi = 0; }
else          { qpc_ok = 1; period = qpf / 30; QueryPerformanceCounter(&next); }

for (;;) {
    pump_messages();
    now = qpc_ok ? QueryPerformanceCounter() : timeGetTime();   // 0x13DC390 / 0x13DC394

    if (deadline > now) continue;                  // busy wait while focused, no Sleep
    if (!focused) { Sleep(2); continue; }

    begin_frame();                                 // vtable call on the device object
    update_and_render_once();
    present();

    deadline += period;                            // 0x415202
    if (deadline < now) deadline = now + period;   // resync after a hitch
    frame_done = 1;                                // 0x610DE0
}
```

The period is computed **once**, at start-up, as `QueryPerformanceFrequency / 30`
(`PUSH 0x1E` at `0x414EFA`, `__alldiv` at `0x576B10`); the 32-bit quotient goes to `0x610DDC`.
On a 10 MHz QPC that is 333 333 ticks.

Two details matter later:

* **No measured delta.** `now` is used for the deadline comparison and nothing else. The game logic
  never sees a measured frame time.
* **A doubling path.** `0xECB218` makes the *next* step `2 × period` (block at
  `0x4151F3`–`0x415223`), i.e. a 15 Hz cadence. Only the loop touches the flag, so what sets it is
  still open (`docs/re/OPEN-QUESTIONS.md` Q8); it is one candidate for the documented 15 fps cutscene
  cap, not a proven one.

## 2. What the game reads as time

Three mechanisms, mixed freely:

| Mechanism | Where | Size |
|---|---|---|
| Dynamic: `1 / fps` | `FUN_0055AE60` (`0x55AE60`) → `1.0 / 0x5D5248` | ≥ 260 call sites |
| Raw fps | `FUN_0055AE50` (`0x55AE50`) → `0x5D5248` | used in period maths |
| Hard-coded `1/30` | float `0x3D088889` at `0x5B7E80` (`.rdata`) | ≈ 66 readers |
| Hard-coded `1/30`, inline | `MOV [ESI+0x7DC560], 0x3D088889` at `0x4116BB` | 1 site |
| Derived `1/(fps × scale)` | `0x614FE8`…`0x614FF4` via `FUN_0045E830` | 1 writer, 1 reader |
| Tick counting | frame counter `0x013DC324`, per-object counters, `frame & N` gates | unknown, the risk |

The fps global is written once, during graphics init:

```
0x403169:  MOV dword ptr [0x5D5248], 0x1E      ; inside FUN_00402F20
```

`FUN_0055AE60` returns it as `1.0 / (float)fps` and is used all over the gameplay module:
entity motion, camera lerps, timers, effects. That is good news — a large part of the game is
already "frame-rate aware", just not "frame-rate independent", because the divisor is a constant
rather than a measured delta.

The bad news is the third row. A representative sample of tick-counted logic, all verified:

* `FUN_0053C250` (`0x53C250`) gates work on `(frame & 3) == 0` and `(frame & 0x1F) == 0` — every 4th
  and every 32nd tick.
* `FUN_00515A10` (`0x515A10`) computes `sin(i * 2π / (fps * 0.033333335 * 32))`. At 30 fps that
  denominator is 32; at 60 fps it is 64, so a light effect changes period. The `0.033333335` is
  hard-coded, so even this "fps-aware" expression assumes 30.
* `FUN_00534590` (`0x534590`) adds `speed * 0.033333335` to an angle per tick.

## 3. The four knobs, and what each one does

| Knob | Address | Change | Effect on its own |
|---|---|---|---|
| Scheduler period | `0x414EFB` | `1E` → `3C` | Loop runs at 60 Hz, but dt stays `1/30`: everything scaled by the global runs **2× fast**. |
| fps global | `0x40316F` | `1E 00 00 00` → `3C 00 00 00` | `dt = 1/60` while the loop still runs at 30: everything scaled runs **half speed**. |
| `.rdata` constant | `0x5B7E80` | `1/30` → `1/60` | Only code that reads the constant changes; tick-counted logic unaffected. |
| inline constant | `0x4116BB` | `1/30` → `1/60` | One object initializer; no global effect. |

Used together (period 60 Hz + fps 60 + both constants 1/60), the frame-rate-aware majority of the
game keeps its wall-clock speed. What remains is the tick-counted logic, which now runs twice as
often per second. That is exactly the class of bug the public attempts hit:
* an attack/animation state machine that counts ticks and compares against a clip length,
* a boss sequence whose window is denominated in frames,
* hit detection that assumes one check per 33 ms,
* audio triggers that fire per tick.

None of these can be fixed by a constant. Each has to be found and re-timed, or the logic has to be
fed a scaled step.

The four rows above are the four ini decisions (`present_fps`, `match_dt`, `experimental`); the
implementation, the gate and the post-init period log are in `docs/architecture/DLL.md`, with the
measured values in `docs/validation/03-time-base-knobs-2026-11-25.md`.

## 4. Why that makes strategy A a long tail

Strategy A (real 60 Hz simulation) is not one patch; it is an inventory problem over the whole game:

1. Turn the four knobs (a day).
2. Find every tick-counted timer/cooldown/gate (unknown size; the frame counter is only one of
   them — most objects keep their own).
3. Decide per site: scale to seconds, or count half as often.
4. Do the same for animation if clips advance by one frame per tick (still unproven; Q4).
5. Re-test every scripted sequence, because the scripts encode timing too.
6. Audio: triggers per tick and streaming positions need their own treatment.

The public attempts stopped after step 1 and called the result unplayable. The honest estimate is
weeks to months, with no guarantee: some sequences may never behave at a rate the designers did not
target.

## 5. Why strategy B (interpolate presentation) is the safer bet

Strategy B leaves the simulation at 30 Hz and changes only what is drawn between ticks. The
engine's state after tick *N* and tick *N+1* is all you need; nothing in the game logic changes, so
none of the classes above can break.

The price is an interpolation layer the engine does not have: capture transforms at tick
boundaries, blend them at draw time with `alpha = (now - tickStart) / tickPeriod`, and feed the
blend into the camera, the actor nodes and (where it matters) the bone matrices. The design and the
staged plan are in `docs/architecture/INTERPOLATION.md`. The open questions that decide how hard it
is — where world matrices are built, where the camera is uploaded, how skinning works — are the
first three items of `docs/re/OPEN-QUESTIONS.md`.

## 6. Reproducing this

```powershell
python tools\verify-sites.py            # 4/4 sites ok
python tools\verify-sites.py --search   # same sites found by masked signature
```

For the analysis method see "Ghidra recipe" in `AGENTS.md`. The decompiler shows the period
division as `__alldiv()` with no arguments; the truth is the four dwords pushed at `0x414EF9`:
`freq_lo`, `freq_hi`, `0x1E`, `0`. Read the disassembly, not the decompiler, for that one.
