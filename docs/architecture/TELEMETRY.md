# Telemetry

There is no CI and no automated test for this project: a human plays the game. Telemetry is what
turns "it feels smoother" into evidence. Implemented in item `04` (DLL 0.4.0); off by default.

## Hook points

With `[telemetry] csv = 1` the proxy wraps the D3D8 objects it forwards; with `csv = 0` no vtable is
touched and the run is identical to 0.3.0.

| Call | Where the game calls it | Ours |
|---|---|---|
| `IDirect3D8::CreateDevice` (slot 15) | `0x40317E`, `0x4031C1` in `FUN_00402F20` | wrap the returned device |
| `IDirect3DDevice8::BeginScene` (slot 34) | `0x4150B8`, `0x4150C8` in the main loop | QPC frame start |
| `IDirect3DDevice8::Present` (slot 15) | `0x55ADDB` in `FUN_0055ABF0` (args `0,0,0,0`) | QPC around the call, append a row |
| `IDirect3DDevice8::EndScene` (slot 35) | `0x55ADC5` | forwarded untouched |
| `IDirect3DDevice8::Clear` (slot 36) | `0x55ADE9` | forwarded untouched |

The device object is `DAT_006E7D94`; the vtable slot numbers are the DirectX 8 SDK order
(`docs/re/BINARY-MAP.md`, "D3D8 device calls"). Wrapping copies the original vtable and replaces only
the slots above, so every other method still reaches the upstream module.

## Files

`[telemetry] dir` is an absolute folder; empty means `<DLL folder>\telemetry` with a log line.
`tools\install.ps1` fills a newly created ini with `<repository>\local\telemetry`, which is
git-ignored by `local/`. One run writes:

* `run-<YYYYMMDD-HHMMSS>.csv` — the rows;
* `run-<YYYYMMDD-HHMMSS>.meta.json` — version, both hashes, the ini values, patch counts.

A row is appended only after the loop has stored a non-zero period in `0x610DDC`, so graphics-init
presents do not pollute the file.

## Rows

```
t_ms,frame,tick,period_us,dt_used,pre_us,present_us,alpha,state,px,py,pz,cx,cy,cz,anim
863.885,1,1,33333,0.033333,1330,60,0.0000,0,,,,,,,
MARK,4531.330,112,
```

| Column | Source |
|---|---|
| `t_ms` | QPC since process start |
| `frame` | our present counter |
| `tick` | engine frame counter `0x013DC324` |
| `period_us` | `0x610DDC` converted with `0x13DC398` |
| `dt_used` | `1.0 / 0x5D5248` |
| `pre_us` | first `BeginScene` after the previous `Present` to `Present` entry; on a replay row, the time spent replaying the recorded calls |
| `present_us` | QPC delta around the original `Present` |
| `alpha` | The fraction from tick N-1 to N of the image shown. 0 on the game's own `Present` (the live frame), 0.5 there when the replay blend (`[interp] blend = 1`, DLL 0.8.0) drew ticks N-1/N halfway; 1.0 on a replay row, which shows tick N |
| `state` | `FUN_00555C40` (`0x555C40`) via `0x01236D48`/`0x01236D4C` |
| `px,py,pz,cx,cy,cz,anim` | empty until Q1–Q4 give their sources; not invented |

A `MARK,<t_ms>,<frame>,<note>` row is appended when `F11` is pressed (edge-detected with
`GetAsyncKeyState`). The note is empty until a text mechanism exists; the tester notes the wall-clock
moment in the route instead.

Floats are formatted with a C locale (`_snprintf_s_l`), so the decimal separator stays `.` even if
the game changes the process locale.

## Flushing

Rows live in a static buffer. The CSV is opened, appended and closed when:

* `flush_frames` rows are buffered (minimum 60; the template default is 600),
* the game state changes,
* `F11` is pressed,
* the DLL detaches.

Each flush logs `telemetry: flushed N rows to <path>` at log level 1, which is how a later check
proves the file is not written per frame. On a crash, up to `flush_frames` rows are lost; use a
smaller value for a risky run.

## Analysis

```powershell
python tools\analyze-telemetry.py                 # every local\telemetry\run-*.csv
python tools\analyze-telemetry.py <one.csv>
```

It prints frame-interval and `present_us` mean/median/p95/p99, the `pre_us` distribution, the
`period_us`/`dt_used` modes, the tick-delta histogram and the per-state frame counts. Item `05`
compares those numbers between a stock run and the 60 Hz run on the same save and route.

## Census (DLL 0.6.0)

`[telemetry] census = 1` answers one question for item 07: can one SH4 frame's D3D8 stream be
recorded and replayed? It is independent of `csv` and of `[core] enabled`, patches nothing, and
writes `census-<YYYYMMDD-HHMMSS>.json` to the same folder (on each game-state change, every 900
frames, and at exit; a crash loses at most the frames since the last write).

* Every device slot except `Present`/`BeginScene` gets a forwarder (`src/census.c`) that bumps a
  per-frame counter and jumps to the original method with the stack untouched. `Present` and
  `BeginScene` are counted by the telemetry hooks.
* Typed forwarders on `CreateTexture`/`CreateVertexBuffer`/`CreateIndexBuffer`, `EndScene`,
  `SetTexture`, `SetStreamSource`, `SetIndices`, the four `Draw*` slots and both
  `Set*ShaderConstant` slots track the bound resources and the details below.
* Each created vertex buffer, index buffer and texture has its `Lock`/`LockRect` slot wrapped on a
  copied vtable per class, to count locks of a resource that was already drawn in the same frame.

Per game state the JSON holds `frames`, `slots` (`[total, max per frame]` per device method) and
`detail`:

| Key | Why it matters for replay |
|---|---|
| `draws`, `scenes` | size of the stream to record; more than one scene per frame |
| `draws_outside_scene` | draws the recorder must also capture outside `BeginScene`/`EndScene` |
| `up_draws`, `up_bytes` | `DrawPrimitiveUP` data must be copied at record time |
| `vs_const_regs`, `ps_const_regs` | how many constants a replay must store and blend |
| `vb_locks*`, `ib_locks*`, `tex_locks*` | dynamic data; `*_after_use` means the content changes after a draw in the same frame, so a replay needs a snapshot |
| slots `SetRenderTarget`, `CopyRects`, `GetBackBuffer`, `*StateBlock` | offscreen passes, backbuffer reads, state blocks |

`globals` counts created resources (`vb_dynamic`, `tex_rendertarget`, …), and the log lists the
first 16 render-target textures and a one-line summary per state at exit.

## Replay rows (DLL 0.7.0)

With `[interp] replay = 1` every game `Present` is followed by an extra `Present` of the replayed
frame, and that Present gets its own row: same `tick` and `state`, `alpha = 1.0`, `pre_us` = replay
time, `present_us` around the extra `Present`. So a replay run has two rows per tick and tick
deltas `{0, 1}` in equal numbers; the frame interval is the spacing of all presents. The replay
module (`src/replay.c`) also logs its own counters: replayed and skipped frames by reason, replay
time, restored state calls, buffer and reference high-water marks, failed calls, and device calls
that arrived during `Present` (from the layers below, forwarded unrecorded).

With `[interp] blend = 1` (DLL 0.8.0) the game's row has `alpha = 0.5` when its image was the
blended redraw, and 0 when the frame was shown unblended; the log adds blended frames, blend
time, matched/unmatched/jumped constant blocks and the unblended reasons. `F9` cycles
blend → replay only → stock (DLL 0.8.2); each switch is logged with its game frame, and in stock
mode the game rows have `alpha = 0` with no replay rows.

## Still open

* Positions and animation (`px..anim`) need Q1–Q4; `alpha` needs interpolation.
* One row per presented frame is not the same as one row per *rendered* frame if the game presents
  from more than one device; only the wrapped device is measured.
* The telemetry does not log the window-view state (`0x011D56A0+0x410`) yet; Q15 wants it for the
  stock-vs-60 comparison.
