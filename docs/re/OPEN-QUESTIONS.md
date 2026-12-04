# Open questions

Prioritised. Each one says why it matters, how to answer it, and what evidence settles it. Q1–Q3
gate the interpolation work; Q4 decides whether the engine already has a usable animation clock;
Q8–Q10 decide how expensive strategy A would be if the project ever revisits it.

Answer with an address and bytes, or with a log excerpt. "The code looks like" is not an answer.

## Q1 — Where is the camera matrix built and uploaded?

**Why:** the camera is the cheapest place to prove interpolation (one matrix, no skinning, visible
immediately). If it cannot be interpolated cleanly, the whole approach needs rethinking.

**Method:** find the draw setup that uploads the view/projection transform. In Ghidra, look for
calls to the device vtable `SetTransform` (`IDirect3DDevice8`, slot 44 for `D3DTS_VIEW`,
`D3DTS_PROJECTION`) and for `SetVertexShaderConstantF` writes in the camera region. Then walk one
frame in the loop (`0x414A50`) to see which function updates the camera position each tick.

**Evidence:** the function that computes eye/at/up, the global or object that holds it, and the
instruction that hands it to D3D8.

**Answer (2026-11-25).** The renderer does **not** use `SetTransform`; there is no separate camera
upload. The chain, proven by decompilation (details and addresses in `docs/re/BINARY-MAP.md`,
"Transform pipeline"):

* `0x42A0D0` builds a camera object per frame (`0x41D150` init, `0x41D620` camera state,
  `0x429DF0` matrices).
* The view matrix is at camera `+0xE0`, built by `0x4017F0` from `0x41D0D0` when the dirty bit
  `+0x280 & 1` is set.
* `0x41D1D0` copies it to `0xF8D590`; `0x429DF0` builds the projection `0xF8D510` and the
  combined matrix `0xF8D5D0 = projection × view` via `0x421730`.
* `0x4272E0` copies them into render context `0xF4E720` (view), `0xF4E760` (projection) and
  `0xF4E7A0` (combined); `0x427E60` folds the view into each node's palette; `0x4287F0` uploads the
  3-constant per-node matrices at `0x428E84` (registers `c0x22+3i`) and draws.
* For item 07, interpolate the view at `0xF8D590`/`0xF4E720`, or the combined `0xF8D5D0`, before
  `0x427E60`.

The old premise (D3D8 `SetTransform`, slot 44) was wrong: the SDK slot is 37, and the exe has only
one call site, `0x5AF8C1`, on a wrapper object, not the render path. **Not decomposed yet:** the
eye/at/up math inside `0x4017F0` and the camera-state fill in `0x41D620`/`0xF8D1E0`. The matrix
location and the copy/combine/upload chain are proven; a runtime watch on `0xF8D590` while walking
would close the live-value gap.

## Q2 — Where are the per-node world matrices computed?

**Why:** actors must be interpolated per node, not per draw call. The node update has to be found
before a snapshot layer can be attached.

**Method:** start from `0x553850` (entity update manager) — pick one entity type and follow its
`update` pointer; the transform composition is usually a few calls later. Also search the model /
scene module (`0x53xxxx`–`0x54xxxx`) for a function that multiplies a local matrix by a parent
matrix and stores the result.

**Evidence:** the compose function, the node struct offset that holds the world matrix, and proof
that the draw path reads that same offset.

**Answer (2026-11-25).** There is **no 4x4 in the node**. The node (stride `0x70`) stores a
quaternion and a position; 4x4 matrices are materialised per node into a separate `0x40`-byte
palette when drawing.

* `0x41A150` `node_composeWorldTransform`: parent `+0x50`; world quat `+0x30` = parent world quat
  × local quat `+0x00`; world pos `+0x40` = parent world pos + rotate(local pos `+0x10`, parent
  world quat); scale parent path builds the parent 4x4 and transforms the local position.
* `0x41A060` `node_buildWorldMatrix4x4(node, out)`: quat→matrix, translation to `out+0x30`,
  `out+0x3C = 1.0`; with scale, multiply by the scale matrix via `0x421730`.
* `0x418100` `model_getNode = model[+0x10] + index*0x70`, count `model[+0x14]`.
* `0x418440` `model_buildNodeWorldMatrixArray(model, palette)`: fills one `0x40` matrix per node
  from the node array; only callers are `0x55C650`/`0x55C860`.
* The palette base is `drawObject+0xC0` (render block `+0x0C`), allocated by `0x429850`
  (`count * 0x40`). The fill call is `0x55C782`/`0x55C78C`/`0x55C794`; the draw read is
  `0x429FC8`/`0x429FED` (render context `+0x04`) and `0x427E78`/`0x427F17`/`0x427F32`.

A snapshot layer can key on `node+0x30`/`+0x40` (8 floats) or on `palette + i*0x40`; both are
per-entity and stable across ticks (Q6).

## Q3 — How is skinning done?

**Why:** if vertices are skinned on the CPU each tick, interpolating bone matrices is enough; if a
matrix palette is uploaded per draw, the upload is the hook. If the game pre-bakes a static mesh per
tick, the cost model changes.

**Method:** look for `SetVertexShaderConstantF` calls whose register range covers many matrices,
or a software skinning loop (load vertex → multiply by weights → store). The model module and the
`data\*.bin` animation data are the places to look.

**Evidence:** the upload call (slot, register range, buffer) or the software loop, plus where the
bone matrices come from.

**Answer (2026-11-25).** Skinning is a **matrix palette**, not a CPU vertex loop. `0x4287F0`
copies the staged 3x4 matrices into `0xF629C0`, then for each chunk uploads **3 constants per
bone** at registers `0x22+3i` (stop at `0x5E`) from `0xF629C0 + index*0x40`, and draws with
`DrawIndexedPrimitive` (slot 71) or `DrawIndexedPrimitiveUP` (slot 73). The upload instruction is
`0x428E84` (`PUSH 3; PUSH source; PUSH register; PUSH device; CALL [EDX+0x13C]`). The palette
carries the bone matrices **and** the folded camera view/projection (Q1), which is why there is no
separate camera constant upload.

The earlier `0x429590` lead is **lights**, not skinning: it uploads registers `0x0E`/`0x12` with 3
constants each from the light blocks (`0x426370`). The CPU-skinning alternative is ruled out for
this path.

## Q4 — Do animation clips advance one frame per tick, or by dt?

**Why:** if clips advance per tick, a 60 Hz simulation plays every animation twice as fast, and
strategy A needs an animation-rate fix on top. If they advance by dt, that part is already safe.

**Method:** find the animation evaluator (the code that reads the clip data loaded from
`data\*_anm.bin` and produces bone poses), and check whether the time advance is a literal 1.0, a
`1/fps` or a measured value. Cross-check with `FUN_0055AE60` callers in the `0x53xxxx` range.

**Evidence:** the increment instruction and the field it writes.

**Answer (2026-11-29).** One clip frame per tick, through a **separate timebase** the fps global does
not touch. `0x417DF0(30.0f)` sets `0x00ED57DC = ftol(7680 × 1/30) = 256`; `0x4192A0` adds
`[work+0x38]` to the playhead `[work+0x34]` every tick with no clock. The 30.0f comes from two
`PUSH 0x41F00000` sites, `0x414E09` (loop init) and `0x418C9C` (`sgAnimeInit`); `0x417DF0` has
exactly these two callers. At 60 Hz the clip advances 1.0 frame/tick = 2× wall-clock, and every
animation event (`0x44ECD0`, playhead-crossing) fires 2×. Fix candidate: patch both immediates to
60.0f (`00 00 F0 41` → `00 00 70 42`) when the tick is 60; the step then becomes 128 = 0.5 clip
frame/tick. The `0x545160` action state machine is **not** the clip player; it compares dt-scaled
action time against float windows and is wall-clock-correct. Details: `docs/re/TICK-RATE.md` §3.1.

## Q5 — Which D3D8 entry points are safe to hook?

**Why:** the presentation layer will live in a `d3d8.dll` proxy. `Direct3DCreate8` is the export the
game imports; the device vtable is what we would hook. The GOG wrapper sits between the game and
the real driver, so a hook must chain, not replace.

**Method:** list the vtable layout of the device object (`DAT_006E7D94` in the main loop is the
device-ish object used for `BeginScene`-style calls), and confirm which slots the game calls per
frame (`Present`, `Clear`, `SetTransform`, `SetVertexShaderConstantF`). Compare with the D3D8 SDK
ordering.

**Evidence:** slot numbers with their observed arguments, plus proof that the original is still
called.

**Answer (2026-11-25).** The game calls `IDirect3DDevice8` methods on `DAT_006E7D94`:

* `BeginScene` slot 34 (`+0x88`) at `0x4150B8` and `0x4150C8`, `this` only;
* `EndScene` slot 35 (`+0x8C`) at `0x55ADC5`;
* `Present` slot 15 (`+0x3C`) at `0x55ADDB` with `this,0,0,0,0`;
* `Clear` slot 36 (`+0x90`) at `0x55ADE9`;
* `SetTextureStageState` slot 63 (`+0xFC`) in the same per-frame function `FUN_0055ABF0`.

The device comes from `IDirect3D8::CreateDevice` (slot 15) at `0x40317E`/`0x4031C1`. Item 04 wraps
`CreateDevice`, `Present` and `BeginScene` on copies of the two vtables and forwards every other slot
to the original; the telemetry rows at 30 and 60 Hz prove the originals are still called and the
frame timing is right (`docs/validation/04-telemetry-2026-11-25.md`).

## Q6 — What owns the transform that drawing uses?

**Why:** interpolation needs a stable identity per drawn object across two ticks. If the entity
slot is not the same object as the drawn node, a pointer-keyed history will not pair up.

**Method:** trace one entity from `0x553850`'s slot to the draw call, recording every pointer
dereference. The scene graph node is usually reachable from the entity, not equal to it.

**Evidence:** the ownership chain, with offsets.

**Answer (2026-11-25).** The drawn object **is** the entity slot's first `0x100` bytes. The chain:

* Slots: base `0x011B6020`, stride `0x430`, 300. `0x553850` walks at `0x011B6424` (slot base +
  `0x404`), calls the update callback at `+0x404`, and passes the slot base.
* `0x553A50` takes a free slot, zeroes `0x430` bytes, sets `slot+0x400 = slot`, and returns the
  slot base. `0x553940` is a bump allocator over the slot's first `0x400` bytes (max `0x100` per
  allocation); the draw object is the slot's first `0x100` bytes.
* `slot+0x408` is the draw-object pointer. The concrete entity draw callback `0x53FAC0` reads
  `[slot+0x408]` and calls `entity_drawModel` (`0x55C650`).
* `0x55CA00` `entity_attachModel` zeroes `0xF0` bytes at the draw object, puts the model at
  `+0x70`, the render block at `+0xB4` and the model pointer at `+0xE0`, and links the node tree.
* `0x55C650` fills the palette from `drawObject+0xE0`/`+0xC0` and submits `+0xB4`.

The slot, draw object, model, node array and palette are per-entity and stable across ticks, so a
history keyed on the slot base (or the model/node pointer) is valid. A runtime watchpoint on
`[slot+0x408]+0xC0 + i*0x40` would confirm the live values.

## Q7 — Particles and effects

**Why:** they are updated per tick and drawn per frame; leaving them at 30 Hz is acceptable for a
first version, but the decision should be explicit.

**Method:** find a particle update that uses `FUN_0055AE60` (several in `0x53xxxx`), and check
whether positions are integrated with dt. If yes, sub-stepping is cheap; if not, interpolate or
freeze.

**Evidence:** the update function and its time source.

## Q8 — The loop's two mode flags and the 15 Hz doubling

**Why:** `0x6E7DAC` and `0xECB324` choose which path runs per iteration, and `0xECB218` doubles the
period. If the doubling is the cutscene cap, then cutscenes will need their own policy in both
strategies.

**Method:** find the writers of all three globals (Ghidra `get_xrefs_to`); if the only writer is the
loop, trace which branch sets them and what calls into that branch. Cross-check in game by logging
their values per frame during a cutscene and during gameplay.

**Evidence:** writer list, plus log rows around a cutscene transition.

**Answer (2026-11-29, code-level).** `0x6E7DAC` is written once at `0x403108` from EBP during
graphics init (no other writer); `0xECB218` is written and read only by the loop; `0xECB324` has
absolute writers at `0x4EF9C1`, `0x4EFA28` and `0x4F3514`, and every one stores 0. The `0x4151D9`
double-step branch requires `0x6E7DAC != 0 && 0xECB324 != 0`, so it is unreachable in this build.
The 15 fps / 15 Hz cutscene-cap hypothesis is therefore not supported; the intro-movie player is a
separate fps-aware path (`0x515910`/`0x517240`). **Open:** what value `0x6E7DAC` gets in the owner's
setup; whether `0xECB324` can be written indirectly through a pointer.

## Q9 — Audio timing

**Why:** "sound slightly late" is the only symptom reported by the public 60 fps attempts that is
not obviously gameplay. Audio may be on a timer thread (drifts) or tick-driven (doubles).

**Method:** `DirectSoundCreate8` callers, `timeSetEvent`/`timeKillEvent` users, and any per-tick
`sound->play` path. Log trigger timestamps in M1.

**Evidence:** the trigger path and whether it reads `FUN_0055AE60`.

**Answer (2026-11-29, code-level):** see Q20. The engine is QPC-based; emission is tick-based;
the footstep and door trigger paths are still open.

## Q10 — How much tick-counted logic is there really?

**Why:** this is the size of strategy A. A cheap upper bound is better than a guess.

**Method:** instrument the frame counter and every per-object countdown you can find; run a scripted
route at 30 Hz and count how many state changes are frame-denominated rather than time-denominated.
Static complement: search for `DEC` on object fields that are then compared to zero, and for
`frame & N` patterns.

**Evidence:** a count with the sample route, and the list of sites re-timed.

**60 Hz observation (2026-11-25).** With the tick at 60 Hz and dt matched, footsteps and head bob
ran about twice as fast while movement did not read as 2× speed (owner report, recorded in
`docs/validation/03-time-base-knobs-2026-11-25.md`). That is the tick-counted class; the
timer/address is not identified yet. The window-view state machine at `0x54F990` is a confirmed
tick-counted sequence and produced the crash in Q15.

**A/B note (2026-11-25).** On the measured route the 60 Hz run had one tick per presented frame and
no speed complaint at first; after seeing the numbers the owner reported both walking speed and
head bob as faster ("ganske sikker") and suggested an audio comparison. The earlier apartment run
had them at double cadence, so the class is real; the address is still open. Recording the footsteps
on the same route at both rates and comparing the intervals is the cheap objective follow-up.

**Answer (2026-11-29, code-level).** Both are pose-driven, not tick-gated. Footsteps: `0x535760`
(called from the player visual update `0x534AE0`) compares the walk clip's foot bone (node `0x16` /
`0x18`, via `0x55C370`) with the root, threshold 9.0 (28.0 in states 5/6), edge-latched at
`0x010A1D60` / `0x010A1D61`, and plays SE `0x9C4B` (room branch `0x9C4F`) through `0x56C9B0`. There
is no counter, distance accumulator or `frame & N`. Head bob: no camera oscillator exists; the eye
motion is the animated body. `0x530C60` smooths a foot-plant value (`0.1·new + 0.9·old` per tick)
and `0x531BF0` accumulates foot penetration, so those two converge 2× at 60 Hz, but the visible bob
follows the clip. Fix: the animation timebase (Q4). No footstep patch is needed once the clip is
correct.

## Q11 — What is the actual present interval?

**Why:** the project should not attribute to the scheduler what the driver or the GOG wrapper does.
`dxcfg.ini` has `fpslimit=0`, but that must be measured, not assumed.

**Method:** in M1, log `QueryPerformanceCounter` before and after `Present` for 600 frames at 30 Hz
and at 60 Hz, on the same scene. Report mean/median/p99.

**Evidence:** a CSV in `docs/validation/`, plus the same numbers with the DLL disabled.

**Partial answer (2026-11-25).** Item 04 logs `present_us` around `Present` and `t_ms` per frame.
Short stock and 60 Hz runs (not the full 600-frame A/B):

| Run | frame interval mean/median | present_us mean/median | p99 |
|---|---|---|---|
| stock, `enabled=0` | 33.254 / 33.333 ms | 399 / 364 us | 655 us |
| 60 Hz tick, `match_dt=1` | 16.644 / 16.664 ms | 367 / 322 us | 544 us |

The frame interval follows the scheduler, and Present is ~0.35 ms, far below the interval. The full
A/B on one save and route is item 05.

**A/B route numbers (2026-11-25).** Over the measured route segments: stock `present_us` mean 288,
median 276, p99 438; 60 Hz mean 254, median 242, p99 424. Frame intervals 33.333 ms vs 16.667 ms.
See `docs/validation/first-ab-2026-11-25.md`.

## Q12 — Does the GOG wrapper add pacing or vsync behaviour of its own?

**Why:** if it does, the A/B comparison is measuring two limiters.

**Method:** same as Q11 with the wrapper's `vsync` setting flipped in `dxcfg.ini` (the file is
GOG's; change it with the game closed and restore it afterwards).

**Evidence:** the two distributions side by side.

## Q13 — What is sh4modloader's plugin ABI, and is it enough for us?

**Why:** `plugins\OTSMod.dll` exports `LoadPlugin(int)`, `UnloadPlugin()`, `Update()` and
`ExecuteCommand(std::vector<std::string>)`, and `d3d8.dll` in the game folder is the framework that
loads them (`docs/re/INSTALLED-STACK.md`). The shipping artifact is the standalone proxy regardless
(`docs/architecture/DLL.md`), but if `Update` is per frame, an optional plugin build gives
sh4modloader users a per-frame entry point without a second proxy in the chain — and gives the
project a much faster dev loop.

**Method:** a stub DLL in `plugins\` exporting those four symbols, one log line each, then read
`SH4Framework :: Loading plugin …` and count `Update` calls. Then disassemble `OTSMod.dll` to see
what it does with the `int` argument and where it stores state. Check the thread `Update` runs on:
if it is not the render thread, the plugin route cannot host the presentation work.

**Evidence:** the log from one launch with the stub, plus the thread id in it.

**Answer (2026-11-25).** `src/probe/plugin_probe.cpp` (`build.bat probe`) was loaded by the installed
framework. One launch gave:

* `LoadPlugin(int)` once, with `4194304` = `0x00400000`, the game's fixed image base. So the `int` is
  the exe base, not a flag.
* `Update()` per frame: call 300 arrived 10.9 s after call 1, i.e. ~30 Hz. It runs on the same
  thread as `DllMain` and `LoadPlugin` — the game's main thread.
* `UnloadPlugin()` was **not** called on a normal `WM_CLOSE` exit, although the process detached
  normally. Do not rely on it.
* `ExecuteCommand` was not called without a command. The framework resolves the plain export names
  (its DLL contains the strings `LoadPlugin`, `UnloadPlugin`, `Update`, `ExecuteCommand`); our stub
  exported both the plain names and OTSMod's decorated names, and no `CSH4Plugin` export was needed.

So an optional plugin build is a viable per-frame entry point on the render thread, and the proxy
stays the shipping artifact. Evidence: `docs/validation/02-dll-skeleton-2026-11-25.md`.

## Q14 — What is `dshow.dll` doing in the folder?

**Why:** 11 MB, exports `CoCreateGuid`/`CoInitialize`/`CoTaskMemAlloc` like `ole32`, imports
`DDRAW.dll` and `bcrypt.dll`. The game does not import it in Ghidra's list, so something loads it
by name. If it is another proxy, it may matter for the presentation layer.

**Method:** string scan for what it loads and why it is named `dshow`; check whether it is a movie
path shim (GOG's video wrapper) or a COM proxy.

**Evidence:** the export/import table and one string that names the module it wraps. Low priority;
nothing depends on it yet.

**Partial answer (2026-11-25).** The premise was wrong: `SILENT HILL 4.exe` does import `dshow.dll`
directly (its import table lists `dshow.dll` next to `d3d8.dll`, `DINPUT8.dll`, `DSOUND.dll`), and the
module is loaded in the running process. It is not a `LoadLibrary`-by-name shim. What the Konami
helper named `dshow.dll` wraps is still unexplained.

## Q15 — Why does the 60 Hz tick crash on the second window look?

**Why:** the first 60 Hz owner run ended in `0xc0000005` at fault offset `0x15C670` after the second
look out of the apartment window. It is the first hard blocker for the 60 Hz experiment and decides
whether item 05 can use the apartment route.

**Mechanism (proven from the dump, 2026-11-25):** on the second look the window-view controller
(`0x011D56A0`) is still in state 3 (`+0x410`). `FUN_0054F990` handles states 0/1/2 only; state 3
jumps to the shared tail at `0x54FCB1`, which loads the never-initialised local `[ESP+0xC]`, pushes
it and calls `0x55C650`. At the crash that word was `0xBF800000` (`-1.0f`), which passes the
helper's non-null and 16-byte-alignment checks; the read at `0xBF8000E4` faults. The mode disable
path (`0x54FCD0`) clears `0x010A5900` but never resets `+0x410`, so a completed sequence leaves the
controller in state 3. At 60 Hz the sequence gets twice as many ticks per second and reaches state 3
during the first look; at 30 Hz it may not. Addresses and dump values: `docs/re/BINARY-MAP.md`,
"Window view"; evidence file: `docs/validation/03-time-base-knobs-2026-11-25.md`.

**Method:**
1. Stock control: `[core] enabled = 0`, same save, same two window looks. If it crashes too, the bug
   is not rate-dependent; if not, compare the state at `+0x410` and the counter/threshold in both
   runs (item 04 telemetry can log them).
2. Find where the controller is created/reset and whether any path writes 0 to `+0x410`.
3. Candidate fix: handle state 3 (skip the tail call) or reset `+0x410` in `0x54FCD0`. Implement as a
   new site in `data/sites.json` behind an ini key, verify at 30 and 60 Hz, then re-run the window
   look.

**Control (2026-11-25).** Same installed build, `[core] enabled = 0`, same save, two window looks:
1 min 33 s, film grain full-screen as usual, normal behaviour, **no crash**, normal `process exit`,
no WER event. The state at `+0x410` was not logged, so "stock never reaches state 3" is still
unproven; the crash is supported as 60 Hz-specific but needs the state comparison.

**A/B note (2026-11-25).** The first A/B route deliberately avoided the window view and did not
crash; it does not test Q15. The 60 Hz window view remains an open blocker.

**Evidence:** WER event 2026-11-25 17:30:54 (`0xc0000005`, offset `0x15C670`), dump
`local\crash-28428.dmp`, cdb registers and stack, `docs/validation/03-time-base-knobs-2026-11-25.md`.

**Correction (2026-11-29, code-level).** The fault is not “the second look enters state 3”. State 3
is terminal (“pull-back finished”: the object moves from −2000 to −1200 at 15/tick, ~54 ticks), and
both the state-1 wait path (`0x54FABC`) and every state ≥ 3 (`0x54FA13`) converge on the same tail at
`0x54FCB1`, which loads the never-written `[ESP+0xC]` and calls `0x55C650`. Time to state 3 is
90–240 + 54 ticks ≈ 4.8–9.8 s at 30 Hz, 2.4–4.9 s at 60 Hz, so a short look never reaches it at
30 Hz but can at 60 Hz; once it does, every later tick takes the bad path. No code resets `+0x410`;
`0x54FCD0` is too small for a reset and is the wrong point (it is the scene-teardown path).
**Fix candidate (verified bytes):** `0x54FCB1` `8B 74 24 0C` → `31 F6 90 90` (`XOR ESI,ESI; NOP;
NOP`). `0x55C650` returns immediately on a null pointer (`0x55C65D TEST EBX,EBX; JZ`), so the call
becomes a harmless no-op; it removes both bad calls and cannot add behaviour stock did not have.
Signature `8B E5 5D C3 8B 74 24 0C 56 E8` is unique at `0x54FCAD`. Safe at 30 Hz; behind a new
`[fixes] window_look` knob. The sibling machine `0x54F770` has the same shape at `0x54F925`
(`8B 7C 24 0C`), but its own transitions cannot reach it; only the shared slot across modes could.
Details: `docs/re/TICK-RATE.md` §3 and §5.1.

## Q16 — Why does the film grain cover half the screen at 60 Hz?

**Why:** the owner saw the film-grain effect cover only half the screen at 60 Hz and did not
remember it from stock. If it is tick-driven it is another effect that assumes 30 Hz; if not, it is
unrelated and must not be blamed on the knob.

**Method:** capture the same view at stock and at 60 Hz; find the full-screen noise/static pass in
the draw path and check whether its quad, UV offset or alpha is advanced per tick, by the hard-coded
constants, or by a render-target size. Check whether it correlates with the window-view or
scene-transition code.

**Evidence:** two screenshots of the same spot plus the draw call and source of the effect. Cross-ref
Q7 (particles and effects).

**Observation (2026-11-25).** The first A/B reproduced it: half-screen grain in **2/2** 60 Hz runs
(the short apartment run and the measured route), full-screen in the stock baseline and the stock
control. The A/B route ran entirely in game state 6 in both runs, so it is not a state-change
artifact in this sample. No mechanism yet; a screenshot at the moment it happens is the next useful
capture.

**Answer (2026-11-29, code-level).** It was a **patch artifact**, not a 60 Hz tick-rate bug. The
effect at `0x567040` builds a 30 × 40 grid of quads; the row step is `height × 0.033333335` and the
column step is `width × 0.025`. With 30 rows the 1/30 step is exactly full-screen. The old 60 Hz run
used `match_dt=1`, which patches `0x5B7E80` to 1/60, so the 30 rows covered only half the height.
Keeping 1/30 (and patching only the true 1/60 readers) fixes it. This is also the proof that the
global `1/30` patch is unsafe: `docs/re/TICK-RATE.md` §2.1.

## Q17 — Does the 60 Hz tick preserve movement speed?

**Why:** the first A/B route was **12.2 % shorter** at 60 Hz (14.500 s vs 12.733 s), not the 2x a
missing dt would cause, but not equal either. Movement is supposed to be dt-scaled; a residual
difference decides whether strategy A needs a movement fix on top of the tick and dt.

**Method:** repeat the same route at both rates with the same markers, or add player position
(`px,py,pz`) to telemetry once Q2 gives the offsets, and compare distance/time rather than
hand-timed F11 markers. A longer route reduces the marker variance.

**Owner report (2026-11-25).** Both walking speed and head bob felt faster at 60 Hz ("ganske
sikker"), though the owner notes it is hard to be certain and suggests recording the audio to
compare. The 12.2 % shorter route and the report are two independent signals pointing the same way;
the mechanism is still unknown. An audio capture of the footsteps on the same route is the cheapest
objective test of the *gait* tempo; position columns would measure movement itself.

**Evidence:** `docs/validation/first-ab-2026-11-25.md`; both CSVs in `local\telemetry\`.

**Answer (2026-11-29, code-level, likely).** Walk is dt-normalised: `0x52EEE0` ends with
`p[0] = (1/fps) × stick_fwd × 30.0` (`0x52F222` CALL dt, `0x52F22D` FMUL 30.0), so at 60 Hz the
per-tick step halves and the wall-clock speed is unchanged. Turn is not: mover B (`0x52D710`) adds
`turn_axis × 1/15` to the heading per tick, reading the frozen `0x5B7E88` (`0x52D863`), which the
60 Hz knobs do not patch; at 60 Hz the turn rate doubles. On a walk-and-turn route, two 180°
turnarounds at 1.57–1.96 s each save 1.57–1.96 s — the measured 1.77 s (12.2 %) is inside that
range. If mover A (`0x534AE0`/`0x534590`) is the live one, its turn uses the shared `0x5B7E80`,
which the **old** `match_dt=1` run patched — so the 12.2 % would be unexplained and mover B is the
better fit. Under the new “keep 1/30” plan, whichever mover is live needs a local operand patch
(B: `0x52D865` to a 1/30 float; A: `0x5345A9` to a 1/60 float). **Open:** which mover the player
slot calls (both are indirect; no static callers); a runtime watch of `0x52D863` vs `0x5345A9`
while turning settles it. Candidate fix: patch only the live mover's operand, not the global
`0x5B7E88` (13 readers) or `0x5B7E80` (66 readers).

## Q18 — Where is the scene drawn relative to the simulation tick?

**Why:** item 07's 60/30 split skips `0x42D1A0` on every other frame. If the scene draw sits
outside the skipped calls, the extra frame shows a new image; if it sits inside, the extra frame is
empty.

**Answer (2026-11-28, code-level).** Inside. SH4 has no separate draw pass: each entity's per-tick
callback (`[slot+0x404]`, walked by `0x553850`) updates its state **and** calls `entity_drawModel`
(`0x55C650`); the state handlers (`0x611964`, gameplay `0x42D0E0` → `0x4EFB80`) drive the
category walks. Example: `0x53FAC0` draws, then advances `obj+0xF4` and calls `rand()`
(`0x4215D0`). So:

* the split's extra frames are black by construction (intro, menu and gameplay alike), which is what
  the owner saw; keeping `0x4EFBC0` cannot fix it;
* there is no draw-only entry point, and calling the callbacks twice per tick changes gameplay;
* `0xF8D590` at `BeginScene` is the previous frame's leftover, which explains the bad blend source.

**Consequence for the plan:** approach B (30 Hz simulation, 60 Hz presentation) is only possible at
the D3D level: record the device calls of the tick frame and replay them on the extra frame, with
vertex-shader constants blended between two recorded ticks. The alternative is strategy A (run the
tick at 60 Hz and fix the tick-counted logic, Q10/Q15/Q16/Q17). Addresses and evidence:
`docs/re/BINARY-MAP.md`, "Drawing happens inside the tick".

**Census (2026-11-28, DLL 0.6.0, stock behaviour).** Gameplay frames have one scene, 67 draws
(max 96), ~168 vertex-shader constant registers (max 296), ≤ 226 KB of `DrawPrimitiveUP` data,
~2 render-target switches and 1 `CopyRects`; there are no dynamic buffers or textures, no lock
of a resource already drawn in the frame, no draws outside a scene and no state blocks. Record/replay
is feasible. Evidence: `docs/validation/07-d3d8-census-2026-11-28.md`.

**Not yet proven:** a runtime capture of the black frame itself; which `DrawPrimitiveUP` draws are
pre-transformed 3D (constant blending cannot move them); how often draw *i* pairs with draw *i* of
the next tick.

## Q19 — Does the RNG advance per tick, and does the sequence diverge at 60 Hz?

**Why:** the animation and movement work assumes per-tick randomness is cosmetic; if AI, hit or
spawn decisions consume the same LCG, a 60 Hz tick changes outcomes, not just timing.

**Answer (2026-11-29, code-level).** The CRT LCG `_rand` is at `0x5771A6`; its state is `_holdrand`
in the per-thread data (`__getptd()+0x14`), seeded to 1 at `0x57A2EB`; wrappers are `0x4215D0`
(`[0, 0.99]`), `0x421620` (`[-0.99, 0.99]`) and `0x421680`. Proven per-tick consumers: `0x53FAC0`
(2 draws), `0x53C250` (every 4th tick) and `0x4304F0` → `0x42FCD0` (3 draws every 32nd tick); raw
`_rand` is also called directly by spawn logic. At 60 Hz the draws per second roughly double and
every later consumer of the same LCG gets a different value for the same tick index, so outcomes
diverge in sequence, not only in count. **Open:** which draws reach gameplay decisions, and the
policy (advance the LCG a fixed amount per tick index, or gate the cosmetic draws). Evidence:
`docs/re/TICK-RATE.md` §3.

## Q20 — Is audio tick-coupled?

**Why:** the public 60 fps attempts reported sound “slightly late”; emission rate and voice
starvation are the two code-level candidates.

**Answer (2026-11-29, code-level).** The engine is wall-clock: voice playback time is QPC-derived
(`0x40DED0` accumulates `(QPC − start) / QPF`; `0x411600` stores `1/QPF`), and mixer fades are
stepped with `1/fps` (`0x56DC30`, `0x56DDC0`, `0x56E310`). Emission is tick-coupled: entity
callbacks run once per tick and delayed SE counters (e.g. `0x4D3E40`) are tick-denominated, so at
60 Hz a “delay 15” fires in 0.25 s instead of 0.5 s. The driver has four sources per instance
(`0x4116F0`); a fifth simultaneous trigger is silently dropped, and doubling the trigger rate
doubles contention. **Footstep path (2026-11-29, code-level).** `0x535760`, called from the player visual update
`0x534AE0`, tests the walk clip's foot bone against the root, edge-latches at
`0x010A1D60`/`0x010A1D61`, and calls `0x56C9B0(id, vol, angle, 0, 1)` with SE `0x9C4B` (room branch
`0x9C4F`). It is pose-driven, so it follows the clip; fixing the animation timebase (Q4) fixes the
footstep cadence. **Open:** the door/ambience trigger path, and whether stream refill cadence is
audible. There is no mixer thread; one loader thread and an MM-timer feeder (`0x5B1350`,
`timeSetEvent`). The loop split in the item-07 builds also runs `0x56E470` outside the `0xED576C`
gate, which already makes the fades 2× fast there.

## Q21 — Are cutscenes and scripts tick-denominated?

**Why:** a 300-frame cutscene wait would halve at 60 Hz; this is the class most likely to need
per-site re-timing.

**Answer (2026-11-29, code-level).** The eight state handlers are poll/flag machines, not tick
counters: state 0 boot/logos, 1/2 menu, 3 loader, 4 pre-game transition, 5 transitional, 6
gameplay, 7 quit. The gameplay event system is `0x4EFB80` with a 16-entry phase table at
`0x62BC64`; scene boot is phases 1–3 (`0x4EFA30` → `0x50DB10`, `0x5278C0`, `0x4CD060`), and normal
play is phase 10 (`0x4EF880`). Time idioms found: QPC seconds (menus, already correct), `fps × N`
ticks (self-correcting with fps = 60), raw ticks (confirmed at `0x5278C0`: `CMP ECX,0x80` is
4.27 s at 30 Hz, 2.13 s at 60 Hz), and async polls. No generic script bytecode VM was found; event
data is `event_*.bin`. **Open:** whether cutscenes are a phase or events inside phase 10, and a
full sweep for raw-tick waits. Fix candidate for `0x5278C0`: `CMP ECX,0x80` → `CMP ECX,0x100`
(`0x527975`).

## Q22 — Which readers of the 1/30 constant need a local re-time?

**Why:** the existing `match_dt` knob patches `0x5B7E80` globally to 1/60; if the readers disagree,
that is either the wrong technique or a hidden bug in every 60 Hz run so far.

**Answer (2026-11-29, code-level, 66 readers).** The constant is overloaded: 48 are reference frame
durations (`fps × 1/30 × N`, self-correcting at 60 Hz while the constant stays 1/30), 5 are
seconds→ticks (`fps × fps × 1/30`, need 1/60), 2 are true deltas (`x += v × 1/30`, need 1/60), 5
are second-denominated comparisons (keep 1/30), and 6 are non-time (keep 1/30; the film grain is
here). **Consequence:** do not patch `0x5B7E80` globally. Keep 1/30 and patch the 2 delta and 5
seconds→ticks readers locally. The inline `0x4116BB` is a QPF-failure fallback (no-op), and
`0x614FF0` is derived from fps (no patch). Details and examples: `docs/re/TICK-RATE.md` §2.1.

## Q23 — Why does the window-look shake run 2× at 60 Hz?

**Why:** Q15's crash is fixed by the `0x54FCB1` null call, but the look sequence itself is still
tick-counted.

**Partial answer (2026-11-29).** State 1 increments `0x010A5880` per tick and compares it with a
random threshold `0x010A5884` in `0x5A..0xF0`; state 2 moves the camera 15 units/tick. At 60 Hz the
look completes in half the wall-clock time and the shake is twice as fast. **Open:** halve the
state-1 increment, double the random threshold, or gate the sequence to every other tick; decide
after the crash fix is confirmed. Evidence: Q15 correction, `docs/re/TICK-RATE.md` §5.1 #14.

**Knock jolt, answered (2026-12-01).** The shake the owner saw when knocking on the window is a
separate one-tick jolt: `0x54C190` state 3 sets `0x010A57D0` on the click, and the overlay
`0x54C690` lowers the picture by 30 for that tick. `[tick] knock` holds it `rate/30` ticks; owner:
the same at 60 and 30 Hz (`docs/validation/10-knock-2026-12-01.md`). The look-sequence schedule
above is still open.

## Q24 — Can the clip crossfade be corrected in one place?

`0x419500(work, seconds)` computes the step as 1 / (seconds × 30.0) (`FMUL [0x5B7508]` at `0x419525`, bytes
`D8 0D 08 75 5B 00`) and `0x419580` adds it once per tick, so every blend between two clips takes half its time at 60 Hz.
With the current rate as the operand, the step would be right for all five callers (`0x44F20A`, `0x44F295`,
`0x487F09`, `0x55B9BD`, `0x55BBBC`). Read from the code on 2026-12-04 and built as
`[tick] crossfade` (`docs/validation/11-coverage-2026-12-04.md`); not tested in game.

Settles it: check that nothing else writes `+0x10`, that all five callers mean seconds, and that `0x419580` runs once
per tick for each of them. Then log the weight `+0x0C` of one character through a clip change at 60 and 30 Hz. It
touches every animated character, so it needs its own ini key.
