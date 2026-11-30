# Item 03 — the four time-base knobs — 2026-11-25

Build: DLL 0.3.0 (`build\sh4_60fps.dll`, sha256
`3ff00bb0429b95b3d4aa2cdc192a8ed9bb92a3dd700437a4060f6944494a073d`, 151 552 bytes;
`/Brepro`, two consecutive clean builds hashed identically), exe sha256
`1f846769ebc68f953bbe29936f9475b6f9facdef19abdeb404cf71c358f26833`
Config: five combinations, each with `[core] log = 1`; the table below is the whole variable
Baseline: item 02's stock run (`docs/validation/02-dll-skeleton-2026-11-25.md`)

Plan item: `docs/plans/items/03-time-base-knobs.md`
Raw logs: `local/run-2026-11-25/knob-*.log` (not committed)

## What was run

`cmd /c build.bat`, then `tools\install.ps1`. For each case the script wrote the ini, started the
game, waited for the window, ran it for 12 s, closed it with `WM_CLOSE`, and copied
`sh4_60fps.log`. The game reached its intro/title and exited cleanly in all five cases.

## Result

| Case | `enabled` | `present_fps` | `experimental` | `match_dt` | Sites applied | Clock probe |
|---|---|---|---|---|---|---|
| a | 0 | 60 | 1 | 1 | 0 applied, 4 disabled | not started (core off) |
| b | 1 | 60 | 0 | 1 | 0 applied, 4 disabled | not started (gate refused) |
| c | 1 | 60 | 1 | 0 | 1 applied (`sched-period-divisor`) | `period=166666` = 16666 us, `fps_global=30`, `dt=0.033333` |
| d | 1 | 60 | 1 | 1 | 4 applied, 0 disabled | `period=166666` = 16666 us, `fps_global=60`, `dt=0.016667` |
| e | 1 | 30 | 0 | 1 | 0 applied, 4 disabled | not started (stock clock) |

The two values in the item's verify (telemetry `period_us ≈ 16666`, `dt_used ≈ 0.016667`) are what
case d logged, read from the engine's own globals rather than recomputed.

### Case d, verbatim (the 60 Hz tick with dt matched)

```
2026-11-25 17:01:53.733 [24820] core: enabled=1, knobs active
2026-11-25 17:01:53.733 [24820] knobs: present_fps=60 experimental=1 match_dt=1
2026-11-25 17:01:53.733 [24820] WARN knobs: match_dt changes 0x5B7E80; its ~66 readers were sampled, not audited (item 03 audit note), so this stays an experiment
2026-11-25 17:01:53.733 [24820] site sched-period-divisor   ok    VA 0x00414EFB  1E -> 3C
2026-11-25 17:01:53.733 [24820] site fps-global-init        ok    VA 0x0040316F  1E 00 00 00 -> 3C 00 00 00
2026-11-25 17:01:53.733 [24820] site dt-const-rdata         ok    VA 0x005B7E80  89 88 08 3D -> 89 88 88 3C
2026-11-25 17:01:53.733 [24820] site dt-const-inline        ok    VA 0x004116BB  89 88 08 3D -> 89 88 88 3C
2026-11-25 17:01:53.733 [24820] sites: 4/4 verified, 0 disabled
2026-11-25 17:01:53.733 [24820] patches: 4 applied, 0 disabled
2026-11-25 17:01:53.733 [24820] clock: probe started (expected fps=60)
2026-11-25 17:01:54.668 [27240] clock: period=166666 ticks = 16666 us, qpf=10000000, qpc_ok=1
2026-11-25 17:01:54.668 [27240] clock: fps_global=60 expected=60 match=yes dt=0.016667 frame=6
```

### Case c, clock lines (scheduler only, dt left at 1/30)

```
2026-11-25 17:01:41.012 [16408] site sched-period-divisor   ok    VA 0x00414EFB  1E -> 3C
2026-11-25 17:01:41.012 [16408] patches: 1 applied, 3 disabled
2026-11-25 17:01:41.012 [16408] clock: probe started (expected fps=30)
2026-11-25 17:01:41.940 [27624] clock: period=166666 ticks = 16666 us, qpf=10000000, qpc_ok=1
2026-11-25 17:01:41.940 [27624] clock: fps_global=30 expected=30 match=yes dt=0.033333 frame=6
```

### Case b, the experimental gate

```
2026-11-25 17:01:28.315 [26644] WARN knobs: present_fps=60 refused because experimental=0; using stock 30 (a raised tick rate changes game speed)
2026-11-25 17:01:28.315 [26644] knobs: present_fps=30 -> stock clock, 0 sites enabled
2026-11-25 17:01:28.315 [26644] patches: 0 applied, 4 disabled
```

The clock probe waits for the engine's frame counter (`0x013DC324`) to move before it reads
`0x610DDC`, `0x13DC398` and `0x5D5248`. An earlier attempt read the pre-init `.data` values because
`0x610DDC` is not zero before the loop runs; the probe now has a tick to prove the loop started.

## Interpretation

* The two keys are independent: `present_fps` alone enables exactly one site and leaves the dt sites
  at their original bytes; `match_dt` adds exactly the other three.
* The `experimental` gate refuses a 60 Hz tick with a clear line and leaves every byte untouched.
* `match_dt` at `present_fps = 30` is a no-op and says so.
* The scheduler really moved: the period the engine stored is `166666` ticks at QPF `10000000`, i.e.
  16666 us, and the fps global is 60 only when its immediate was patched.
* Nothing here proves long-run stability or gameplay correctness; each case ran 12 s in the intro.

## Owner run (60 Hz) — 2026-11-25 17:28–17:30

Config: `enabled = 1`, `present_fps = 60`, `experimental = 1`, `match_dt = 1`, `log = 1`. The owner
loaded the apartment save and played; the session lasted 2 min 38 s and ended in a crash.

As reported (the Norwegian quotes are the owner's own):

* The first effect noticed: the film-grain effect covered only half the screen ("film grain bare
  dekket halve skjermen"). The owner did not remember seeing that before. Not explained here (Q16).
* The first-person view in the apartment ran at about 60 FPS and was visibly smoother ("den var
  forsåvidt i rundt 60 FPS, så gikk smoothere").
* Footsteps and head bob were much faster than normal ("tråkket mye raskere enn vanlig", "skrittene
  var raskere samt head bob"). Movement itself did not read as 2× speed. This is the expected
  tick-counted class (Q10): a system that counts updates runs twice as often when the tick rate
  doubles, even with dt matched.
* Looking out of the window (the camera view change) worked once; on the second look the game
  crashed to the desktop ("på gang nummer 2 så kræsjet spillet til skrivebordet").

The crash ended the run, per the protocol. The logs show all four sites applied and the clock at
16666 us before the crash; `sh4_60fps.log` has no `process exit` line because the process died.

## Crash analysis (window view, 60 Hz)

Windows Error Reporting, 2026-11-25 17:30:54:

```
Faulting application: SILENT HILL 4.exe, version 1.0.0.1
Exception code: 0xc0000005
Fault offset: 0x0015C670          -> VA 0x0055C670, image base 0x00400000
Faulting module: SILENT HILL 4.exe
Process id: 0x6F0C (28428), uptime 2:38
```

The WER dump (`local\crash-28428.dmp`) read with 32-bit cdb:

```
eax=00000001 ebx=bf800000 esi=bf800000 edi=011d56a0
eip=0055c670
0055c670 f683e400000004  test byte ptr [ebx+0E4h],4   ds:bf8000e4=??
STACK_TEXT:
001afcc4 0054fcbb bf800000 011d5aa4 00000000 SILENT_HILL_4+0x15c670
001afd4c 0054fd08 000000b4 00553880 011d56a0 SILENT_HILL_4+0x14fd08
001afe4c 00577a4e 00400000 00000000 016723fa SILENT_HILL_4+0xef8c7
```

Memory from the dump:

```
[0x011d56a0+0x408] = 0x011d56a0     ; controller's camera object (self-pointer)
[0x011d56a0+0x410] = 3              ; window-view state
[0x010a5880] = 0xb1 (177)           ; state-1 tick counter
[0x010a5884] = 0xaf (175)           ; random threshold it passed
[0x010a5860] = 0                    ; other view mode off
[0x010a5900] = 1                    ; window-look mode on
```

Code path:

* `0x55C670` is inside `FUN_0055C650`, a scene/render helper. It checks only that the parameter is
  non-null and 16-byte aligned before reading `[param+0xE4]`. `0xBF800000` passes both checks — it is
  the bit pattern of `-1.0f`, not a pointer — and the read faults at `0xBF8000E4`.
* The call came from `0x54FCB6` inside `FUN_0054F990`, the window-look camera state machine
  (return address `0x54FCBB`). States 0, 1 and 2 are handled by explicit branches; every other
  state jumps to the shared tail at `0x54FCB1`:

  ```
  0054FCB1: 8B 74 24 0C   MOV ESI, [ESP+0xC]   ; an uninitialised local
  0054FCB5: 56            PUSH ESI
  0054FCB6: E8 95 C9 00 00 CALL 0055C650
  ```

  `[ESP+0xC]` is never written by `FUN_0054F990` (the initialised locals start at `[ESP+0x10]`), so
  the call receives whatever the stack holds. At the crash it held `0xBF800000`.
* The state word `[0x011D56A0+0x410]` is 3 at the crash. `FUN_0054F990` increments it; the mode
  disable path `FUN_0054FCD0` clears `0x010A5900` but never resets the state. So the state survives
  a completed window look.

Interpretation: this is a game state-machine bug, not a patch-site failure. The sequence reaches its
"done" state 3, which has no handler; the tail call passes an uninitialised stack word as an object
pointer. At 30 Hz the first look plausibly ends before the sequence reaches state 3; at 60 Hz the
same sequence gets twice as many ticks per second, completes during the first look, and the second
look re-enters in state 3 and faults on its first frame. That matches "the second look crashed"
exactly. The stock control run below is what would confirm the rate dependence.

The half-screen film grain is not explained by this path; it may be a separate effect issue (Q16).

### Stock control (same save, two window looks, `enabled = 0`)

2026-11-25 18:15:53–18:17:26 (1 min 33 s), same installed build, `[core] enabled = 0`: the log shows
4/4 sites verified, 0 applied, 4 disabled, and a normal `process exit`. The owner reports the film
grain covering the whole screen as usual, normal behaviour, and no crash. No new WER event.

The run was short and did not instrument the window-view state, so it does not prove that stock
never reaches state 3. It does show that loading the proxy alone does not cause the crash, and it is
consistent with the rate-dependence hypothesis: 60 Hz reached state 3 during the first look, stock
did not in this session.

## Still open

* The stock control: the same two window looks with `[core] enabled = 0` (Q15). Until it runs, the
  crash is "exposed by 60 Hz", not yet "only at 60 Hz".
* A fix for the window-view crash (handle state 3, or reset the state when the mode is disabled) is
  not implemented; Q15 names the candidates.
* The half-screen film grain (Q16).
* The address of the head-bob/footstep timer that ran at double rate (Q10); it is the expected class
  but has no site yet.
* Per-frame telemetry (item 04) is what turns `period_us`/`dt_used` into a CSV per combination; this
  file's values come from the same globals but a single post-init sample.
* The `0x5B7E80` reader audit is incomplete (≈ 66 readers sampled, not each one confirmed
  time-related), so `match_dt` stays off by default and guarded by `experimental`.
* The 15 Hz doubling path (`0xECB218`, Q8) changes the *next* period. At a 60 Hz base it would
  produce 30 Hz, not 15 Hz; nothing in this run tested a cutscene.
