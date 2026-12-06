# Address map

Every row was proven from the installed build during item `01` (2026-11-25). "Evidence" is the
observation that pins it down, not a guess from the shape of the code. Re-run
`python tools\verify-sites.py` after any game update: the byte rows in `data/sites.json` are the
machine-checked subset of this table.

Build: GOG, file version 1.0.0.1, 2 793 472 bytes, PE32, image base `0x00400000`, no ASLR.
Reference: `docs/re/TIME-BASE.md` for the narrative.

## Clock and frame loop

| Address | Kind | What | Evidence |
|---|---|---|---|
| `0x414A50` | function | Main loop: messages, deadline gate, update+render, deadline advance | Decompiled; calls QPC and the device vtable |
| `0x414EF9`–`0x414F0E` | code | `period = QPF / 30`; pushes `freq_lo, freq_hi, 0x1E, 0` | Disassembly at `0x414EF9`: `PUSH ESI; PUSH 0x1E; …; CALL 0x576B10` |
| `0x414EFA` | immediate | The `30` in that division | `6A 1E`, verified in `data/sites.json` |
| `0x576B10` | function | 64-bit divide helper (Ghidra labels it `__alldiv`) | Called with the four dwords above |
| `0x576B10` note | — | Decompiler prints `__alldiv()` with no arguments | Read the pushes, not the pseudocode |
| `0x610DDC` | dword | Frame period in QPC ticks (low 32 bits) | Written right after the division |
| `0xECB330` / `0xECB334` | qword | Deadline (low/high) | Added to and compared in the loop |
| `0x13DC390` / `0x13DC394` | qword | Current time (low/high) | Written per iteration, compared with deadline |
| `0x13DC398` | qword | QPC frequency | Filled by `QueryPerformanceFrequency` |
| `0xECB328` | dword | QPC available flag (0 = `timeGetTime` fallback) | Branches right after the frequency call |
| `0xECB218` | dword | Makes the next period `2 × period` (15 Hz path) | Written/read at `0x4151F3`–`0x415223` only |
| `0x610DE0` | dword | Set to 1 after a rendered frame | Only writer is the loop |
| `0x00ED576C` | dword | Update-skip flag: nonzero skips the `0x42D1A0` state update and the `0x4EFBC0` frame update | Read at `0x4150E2` and `0x4150F9`; no writer in the exe. Item 07 toggles it externally to get 60 presents with 30 updates |
| `0x4150FF` | code | `JNZ 0x415106` (`75 05`) skips `CALL 0x4EFBC0` when `0x00ED576C` is nonzero; patched to `90 90` by `data/sites.json` site `interp-keep-frame-update` so the frame update still runs on skipped simulation frames | Disassembly at `0x4150F9`–`0x415101`; site verified 5/5 |

## The fps global

| Address | Kind | What | Evidence |
|---|---|---|---|
| `0x5D5248` | dword | fps used by the whole engine (30) | `FUN_0055AE50` returns it; `0x403169` writes it |
| `0x403169` | code | `MOV [0x5D5248], 0x1E` inside `FUN_00402F20` | Disassembly; immediate verified |
| `0x55AE50` | function | `return fps;` | One-line decompile |
| `0x55AE60` | function | `return 1.0 / fps;` | One-line decompile; ≥ 260 call sites |

## Hard-coded 1/30

| Address | Kind | What | Evidence |
|---|---|---|---|
| `0x5B7E80` | float in `.rdata` | `0.0333333f` (`0x3D088889`), shared by ≈ 66 readers | `search_byte_patterns 8988083D`; xref list |
| `0x5B7E88` | float | `0.0666667f` (1/15), the next entry | Memory at `0x5B7E80` |
| `0x4116BB` | immediate | `MOV [ESI+0x7DC560], 0x3D088889` in `FUN_00411600` | Disassembly; verified |
| `0x614FE8`–`0x614FF4` | dwords | Derived time scale: `1/(fps × scale)` | `FUN_0045E830` writes, `FUN_0045E890` reads |

**Correction (2026-11-29):** the float is mostly a **reference 30 Hz frame duration**, not a frame
delta, and the global 1/60 patch is not safe. See "Strategy A → The 1/30 constant is overloaded".

## Simulation tick

| Address | Kind | What | Evidence |
|---|---|---|---|
| `0x42D1A0` | function | Per-tick state dispatch; increments the frame counter; calls the entity updater | Decompiled |
| `0x611964` | pointer table (8 entries) | Game-state handlers: `0x42CCD0, 0x42CD40, 0x42CDE0, 0x42CE40, 0x42CF10, 0x42CFF0, 0x42D0E0, 0x42D180` | `read_memory 0x611964`; entries are data, not functions, in Ghidra |
| `0x555C40` | function | Returns `DAT_01236D4C[DAT_01236D48]`, used as the index into the state table (`FUN_00555C40`) | Decompiled one-liner; called by `0x42D1A0` right before the table jump |
| `0x013DC324` | dword | Frame counter, +1 per tick | Written at `0x42D1AC`, read at `0x53C250`, `0x545160` |
| `0x553850` | function | Entity update manager: 300 slots, base `0x011B6424`, stride `0x430`, calls `update(entity)` | Decompiled loop with the 300 count |
| `0x011B6424` | data | Slot array (300 × `0x430` bytes) | Base used by `0x553850` |

## Examples of tick-counted logic

| Address | What it assumes | Evidence |
|---|---|---|
| `0x53C250` | every 4th / every 32nd frame (`frame & 3`, `frame & 0x1F`) | Decompiled conditions |
| `0x515A10` | `fps * 0.033333335 * 32` = 32 frames | Decompiled expression |
| `0x534590` | `angle += speed * 0.033333335` per tick | Decompiled |
| `0x545160` | reads the frame counter | `get_xrefs_to 0x013DC324` |

## D3D8 device calls (item 04 evidence, 2026-11-25)

The game presents through `IDirect3DDevice8` at `0x006E7D94`. Slot numbers are the DirectX 8 SDK
order (`d3d8.h`), and item 04's telemetry rows at 30 and 60 Hz prove the hook points fire.

| Address | Kind | What | Evidence |
|---|---|---|---|
| `0x006E7D94` | dword | `IDirect3DDevice8 *` | read by the loop and the render helpers; written after device creation |
| `0x40317E`, `0x4031C1` | call sites | `IDirect3D8::CreateDevice`, slot 15 (`+0x3C`), inside `FUN_00402F20` | disassembly; the `IDirect3D8` comes from `Direct3DCreate8` at `0x414ED6` |
| `0x4150B8`, `0x4150C8` | call sites | `BeginScene`, slot 34 (`+0x88`), `this` only | disassembly |
| `0x55ABF0` | function | per-frame render/present path | decompiled |
| `0x55ADC5` | call site | `EndScene`, slot 35 (`+0x8C`) | disassembly |
| `0x55ADDB` | call site | `Present`, slot 15 (`+0x3C`), args `this,0,0,0,0` | disassembly |
| `0x55ADE9` | call site | `Clear`, slot 36 (`+0x90`) | disassembly |
| `0x555C40` | function | returns `DAT_01236D4C[DAT_01236D48]` (game state index) | decompiled |
| `0x01236D48` | dword | Game state index | read by `0x555C40` |
| `0x01236D4C` | int array | Game state table | indexed by `0x555C40` |

`0x55ABF0` also calls `SetTextureStageState` (slot 63, `+0xFC`) in a batch; item 04 forwards it and
every other slot through a copied vtable. `docs/architecture/TELEMETRY.md` lists the two wrapped
slots (Present 15, BeginScene 34) and the CreateDevice wrapper.

## Scene renderer reconnaissance (item 06, 2026-11-25)

The first shader-constant uploads found by the Q1 pass are **light parameter blocks**, not the
camera. This section records what is proven so the next pass does not repeat the false lead; the
camera row is still open.

| Address | Kind | What | Evidence |
|---|---|---|---|
| `0x426370` | function | Builds light parameter blocks: scans records at `0x00F3DA20` (stride `0xA0`, type 1), sorts the active ones, packs three float rows per light into `0x00F3E4B0` / `0x00F3E530` | Decompiled; copies fields `+0x40`, `+0x50`, `+0x60` (three vectors) |
| `0x426AC0`, `0x426AE0` | functions | Copy the built blocks into scratch matrices at `0x00F52970` / `0x00F52930` through the matrix-copy pointer at `0x013DC3C4` | Decompiled |
| `0x429590` | function | Uploads the blocks as `SetVertexShaderConstant`: registers `0x0E` and `0x12`, 3 constants each (the earlier camera lead); also builds a render list by entity type at `0x00F4E868` / `0x00F63680` | Disassembly at `0x429718` / `0x42972F`; `0x4296FB` copies blocks |
| `0x4297C0`, `0x4297D0` | wrappers | Scene render entry points; both call `0x429590` | caller lists |
| `0x4272E0` | function | Scene render dispatcher: copies `param_4` into `0x00F4E7A0`, updates the light state and calls the two wrappers | Decompiled; caller `0x429FA0` |
| `0x429FA0` | function | Render setup for a block: stores `param_1[1]`/`param_1[2]` via `0x428170`/`0x428180` into `0x00F4E854`/`0x00F4E858`, updates light state, sets render states, calls `0x4272E0` | Decompiled; caller `0x55C650` |
| `0x42A280`, `0x42A800` | functions | Submit/remove one scene object (type 1–6) into the renderer list at `0x00F8D618` | Decompiled |
| `0x42A630` | function | Updates light/per-object values from an object at `+0xC` (fields `+0x30`..`+0x3C`) and the light records | Decompiled |
| `0x426E20` | function | Render-state setup: `SetRenderState` (slot 50, `+0xC8`) and `SetTextureStageState` (slot 63, `+0xFC`) | Decompiled |
| `0x00F8D5D0` | matrix | Zeroed matrix passed as `param_4` into the scene render; filled indirectly (camera/view candidate) | `read_memory` zero; xrefs `0x429E43`, `0x42A076` |
| `0x00F4E854`, `0x00F4E858` | pointers | The two pointers taken from the render block by `0x429FA0`; the renderer's view/projection candidates | `0x428170`/`0x428180` write them |

Open lead for Q1: the block passed to `0x429FA0` is `entity + 0xB4`; its fields `[1]` and `[2]`
(`entity + 0xB8` / `entity + 0xBC`) are stored as the renderer's two pointers. This is **not yet
proven** and is not in the table as a camera fact.

**Correction (2026-11-25, later the same day):** the camera was found elsewhere — see "Transform
pipeline" below. It is built in `0x42A0D0`/`0x41D0D0` and folded into the per-node palette. The
render-block fields `+0xB8`/`+0xBC` remain unidentified render-block state; they are **not** the
camera.

## Transform pipeline (item 06, verified 2026-11-25)

The renderer does not use `SetTransform` for the camera. The camera view and projection are
combined and folded into the per-node 3x4 vertex-shader palette. Everything below is proven from
the bytes/decompilation; none of it was watched live yet.

**Correction (2026-11-29):** `0x42A0D0` is **one-time** setup; the live camera is `0x012E3E30`
(pointer `0x012E4160`) and the per-frame path is `0x55BDF0` → `0x429DF0(0x012E4160)`. See
"Strategy A → Live camera — corrected hook points".

### Camera

| Address | Kind | What | Evidence |
|---|---|---|---|
| `0x42A0D0` | function | Per-frame camera/scene setup: `0x41D150` initialises a 0x29C-byte camera object on the stack, `0x41D620` fills the camera state, `0x429DF0` builds the matrices | Decompiled |
| `0x41D150` | function | Camera init: copies `DAT_00611250`, sets `+0x40..+0x50` (0.5019, 1.0, 1.1667, 50.0, 10000.0) and sets dirty bit `+0x280 & 1` | Decompiled |
| `0x41D0D0` | function | If dirty: builds the view matrix at camera `+0xE0` via `0x4017F0`, calls `0x41CA90`/`0x41CB60`/`0x41CC30`, clears the bit, then `0x421730(camera+0x200, camera+0x60, camera+0xE0)` and `0x421730(camera+0x240, camera+0xA0, camera+0xE0)` | Decompiled |
| `0x41D1D0` | function | Copies camera `+0xE0` into the view global `0x00F8D590` (`0x421710`) | Decompiled |
| `0x429DF0` | function | `0x41D1D0(camera, 0xF8D590)`; builds the projection `0x00F8D510` via `0x41D200`/`0x41D510`/`0x421730`/`0x421710`; `0x421730(0xF8D5D0, 0xF8D510, 0xF8D590)` = projection × view; `0x575DC0(0xF8D590)` extracts the camera basis | Decompiled |
| `0x42A0A0`, `0x42A0B0`, `0x42A0C0` | getters | Return `0x00F8D590` (view), `0x00F8D510` (projection), `0x00F8D580` (camera vector) | Decompiled |
| `0x4272E0` | function | Copies `0xF8D590`→`0xF4E720`, `0xF8D510`→`0xF4E760`, `0xF8D5D0`→`0xF4E7A0`; `0x4017F0(0xF4E7E0, 0xF4E720)` | Decompiled |
| `0x427E60` | function | Folds the view (`0xF4E720`) with the base matrix and each node palette matrix; stages 4x4s at `0xF8D094+0x14000` / `+0x6000` | Decompiled; calls through `0x13DC3F0` |
| `0x4287F0` | function | Uploads the staged matrices as 3 constants per node (registers `0x22+3i`, source `0xF629C0 + index*0x40`) at `0x428E84`; draws with `DrawIndexedPrimitive` (slot 71, `+0x11C`) and `DrawIndexedPrimitiveUP` (slot 73, `+0x124`) | Disassembly `0x428E70`–`0x428E9B` |
| `0x13DC3F0` | pointer | 4x4 multiply, installed by `0x402400`: SSE body `0x401120`, scalar body `0x401220` | Decompiled |

**Runtime caveat (item 07, 2026-11-28).** `0xF8D590` is **not** a stable main-camera snapshot at
`BeginScene`: the menu trace shows the identity matrix, and the first camera-blend run snapped
1289 of 7001 frames with translation jumps up to 1391 units. Another render pass (shadow/reflection)
or the menu path writes the same global before `BeginScene`. A camera hook must capture the main
camera at `0x42A0D0` (camera setup) or at the main-scene draw, not at `BeginScene`.
The mechanism is in "Drawing happens inside the tick" below: at `BeginScene` the global still holds
the previous frame's last value.

The camera path is therefore:

```
camera object (stack, 0x42A0D0)
  +0xE0  view matrix, built by 0x4017F0 in 0x41D0D0
        │  copied by 0x41D1D0
        ▼
0xF8D590 (view) ──┐
0xF8D510 (projection, 0x429DF0) ├─ 0x421730 → 0xF8D5D0 (projection × view)
0xF8D580 (camera vector, 0x42A0C0) ┘
        │  copied by 0x4272E0
        ▼
0xF4E720 (view), 0xF4E760 (projection), 0xF4E7A0 (combined)
        │  folded per node by 0x427E60
        ▼
staged 3x4 matrices at 0xF8D094+0x6000 / +0x14000
        │  uploaded by 0x4287F0 at 0x428E84, 3 constants per node
        ▼
vertex shader registers c0x22..c0x5D, then DrawIndexedPrimitive
```

So there is no separate camera upload: the view+projection is pre-multiplied into each node's
palette matrix and travels in the same 3-constant upload as the skinning palette. For item 07 the
interpolation point is `0xF4E720` / `0xF8D590` (view) or the combined `0xF8D5D0` before
`0x427E60`, not a D3D8 matrix slot.

**Not decomposed yet:** the eye/at/up math inside `0x4017F0` and the camera-state fill in
`0x41D620` (which feeds `0xF8D1E0`). The view matrix location and the copy/combine/upload chain
are proven; the exact position/target source is not.

### Node transforms

The node has **no 4x4**. It stores a quaternion and a position; 4x4 matrices are materialised per
node into a separate palette when drawing.

| Offset | Field |
|---|---|
| `+0x00` | local quaternion |
| `+0x10` | local position |
| `+0x20` | local scale (3 floats + w) |
| `+0x30` | world quaternion |
| `+0x40` | world position |
| `+0x50` | parent pointer |
| `+0x54` | first child |
| `+0x58` | next sibling |
| `+0x5E` | u16 flags: `0x2` world quat valid, `0x4` world pos valid, `0x8`/`0x10` dirty |
| `+0x5F` | bit 0 = has scale |

| Address | Kind | What | Evidence |
|---|---|---|---|
| `0x41A150` | function | `node_composeWorldTransform(node)`: parent compose, world quat = parent world × local, world pos = parent world pos + rotate(local pos, parent world quat); scale parent path builds the parent 4x4 and transforms the local position | Decompiled; `[ESI+0x50]`, `+0x30`, `+0x40`, `+0x5E`, `+0x5F` |
| `0x41A060` | function | `node_buildWorldMatrix4x4(node, out)`: quat→matrix, translation to `out+0x30`, `out+0x3C=1.0`; if scale, multiply by the scale matrix via `0x421730` | Decompiled; `+0x30..0x3C` |
| `0x418100` | function | `model_getNode(model, index) = model[+0x10] + index*0x70`, count `model[+0x14]` | Decompiled |
| `0x418440` | function | `model_buildNodeWorldMatrixArray(model, palette)`: for each node, `node_buildWorldMatrix4x4(node, palette)`; output stride `0x40` | Decompiled |
| `0x4183F0` | function | `model_updateNodeWorldTransforms(model)`, called by the batch before the loop | Decompiled |

### Palette and draw path

| Address | Kind | What | Evidence |
|---|---|---|---|
| `0x429850` | function | Allocates `count * 0x40` for the matrix palette at `block[3]` (= draw object `+0xC0`); count from `modelFile+0xC` | Decompiled |
| `0x55C782` | instruction | `MOV EAX,[EBX+0xE0]` (model pointer) before the fill | Disassembly |
| `0x55C78C` / `0x55C794` | instructions | `MOV EDX,[EBX+0xC0]` (palette), `PUSH EDX; PUSH EAX; CALL 0x418440` | Disassembly |
| `0x429FC8` / `0x429FED` | instructions | Render context `+0x04` = `[drawObject+0xC0]` (the palette) | Disassembly |
| `0x55C7B4` / `0x55C7C1` | instructions | `LEA EAX,[EBX+0xB4]` (render block), `CALL 0x429FA0` | Disassembly |
| `0x427E78` / `0x427F32` | instructions | `MOV EDI,[ECX+4]` (palette), `ADD EDI,0x40` per node; products staged | Disassembly |

### Skinning

Skinning is a **matrix palette**, not a CPU vertex loop. `0x4287F0` copies the staged 3x4
matrices into `0xF629C0`, then for each chunk uploads 3 constants per bone at registers
`0x22+3i` (stop at `0x5E`) from `0xF629C0 + index*0x40`, and draws with
`DrawIndexedPrimitive` (slot 71) or `DrawIndexedPrimitiveUP` (slot 73). The upload instruction is
`0x428E84` (`PUSH 3; PUSH source; PUSH register; PUSH device; CALL [EDX+0x13C]`). The palette
therefore carries both the bone matrices and the folded camera view/projection.

The earlier `0x429590` lead is **lights**, not skinning: it uploads registers `0x0E`/`0x12` with 3
constants each from the light blocks (`0x426370`). Do not confuse the two 3-constant uploads.

### Entity ownership (Q6)

| Address | Kind | What | Evidence |
|---|---|---|---|
| `0x011B6020` | base | Entity slot base; stride `0x430`, 300 slots | `0x553A50` loop |
| `0x011B6424` | walk base | `0x553850` starts at `0x011B6424` (= slot base + `0x404`), stride `0x10C` dwords = `0x430`; calls the update callback at `+0x404` with the slot base | Decompiled |
| `0x553A50` | function | Finds a free slot, zeroes `0x430` bytes, sets `slot+0x400 = slot`, returns the slot | Decompiled |
| `0x553940` | function | Bump allocator over the slot's first `0x400` bytes (max `0x100` per allocation); the draw object is the slot's first `0x100` bytes | Decompiled |
| `0x55CA00` | function | `entity_attachModel(drawObject, ...)`: zeroes `0xF0` bytes, model at `+0x70`, render block at `+0xB4`, model pointer at `+0xE0`, links the node tree | Decompiled |
| `0x55C1D0` | function | Passes the node count from `modelFile+0xC` to `0x417E40`, which sets `model+0x14` | Decompiled (subagent; `0x4CF770`) |
| `0x53FAC0` | function | Concrete entity draw callback: `iVar1 = [slot+0x408]` (draw object), then `entity_drawModel(iVar1)` (`0x55C650`) | Decompiled |
| `0x55C650` | function | `entity_drawModel`: fills the palette from `drawObject+0xE0`/`+0xC0`, submits the render block `+0xB4` | Decompiled |

The drawn object **is** the entity slot's first `0x100` bytes; the slot, draw object, model, node
array and palette are per-entity and stable across ticks. An interpolation history keyed on the
slot base (or on the model/node pointer) is therefore valid. A runtime watchpoint on
`[slot+0x408]+0xC0 + i*0x40` during a walk would confirm the live values, which this code-only pass
did not do.

### Drawing happens inside the tick (item 07, 2026-11-28)

The engine has **no separate draw pass**. Each entity's per-tick callback both advances its state
and submits its draw; the menu/intro handlers do the same. Skipping `0x42D1A0` therefore skips every
scene draw, and `0x55ABF0` presents a frame that holds only what was drawn outside the tick. This is
why the 60/30 split's extra frames are black.

| Address | Kind | What | Evidence |
|---|---|---|---|
| `0x414A50` loop body | code | Per iteration: `BeginScene` (`0x4150B8`/`0x4150C8`), input/misc (`0x55AE20`, `0x554390`, `0x4059E0`, `0x553C70`), **`0x42D1A0` if `0xED576C == 0`**, `0x56E470`, `0x4EFBC0` if `0xED576C == 0`, `0x5697C0`, `0x56E950`, fade state machine `0x107BF60`, then `0x55ABF0` (EndScene, Present, Clear) | Disassembly `0x4150A0`–`0x41523B` |
| `0x42D1A0` | function | State handler from `0x611964`, frame counter +1, then `0x553850(0)` | Decompiled |
| `0x42D0E0` | function | State-6 (gameplay) handler: sub-state switch at `0x42D164`; one branch calls `0x4EFB80` | Disassembly |
| `0x553850` | function | Walks 300 slots and calls `[slot+0x404](slot)` where `[slot+0x42A] == param` (category); called with `0` by `0x42D1A0` and with `2/4/8/0x10/0x20/0x40` from state code at `0x4EF880`–`0x4EF8F2` | Decompiled; disassembly |
| `0x53FAC0` | function | Example callback: computes a fade from the object, sets node colour, **calls `entity_drawModel`**, then advances `obj+0xF4` and calls `_rand` via `0x4215D0` | Decompiled |
| `0x4215D0` | function | `rand()` scaled to `[0, 0.99]` | Decompiled |
| `0x55C650` | function | `entity_drawModel`; ≥ 40 callers, all inside entity/state callbacks (`0x53FAC0`, `0x542E70`, `0x54D5B0`, `0x54F770`, `0x54F990`, `0x550C70`, `0x45C870`–`0x45C960`, `0x4CF350`, `0x4D31C0`, `0x4EDD40`, …) | `get_xrefs_to 0x55C650` |
| `0x4EFBC0` | function | Post-tick frame work: `0x566AE0`, `0x432010`, `0x565CD0`, `0x4D0030`, `0x50BE60`, `0x42AEA0`, then `0x558860`/`0x559DA0`/`0x559E90` (also called from `0x4053D0`, which runs right after `Present`) | Decompiled |

Consequences:

* There is no "draw only" entry point to call on the extra frame. Running a callback twice per tick
  advances its counters and the C runtime RNG, so it changes gameplay.
* `0xF8D590` at `BeginScene` holds whatever the **previous** frame's last draw left there, because
  all camera setup and scene drawing happen after `BeginScene` inside the tick. That explains the
  identity in menus and the alternating matrices seen by the first camera-blend run.
* An extra presented frame can only show new content if it is produced at the D3D level (record
  the tick frame's device calls and replay them, optionally with blended constants) or if the tick
  itself runs more often (strategy A).

## Screen grab and screen targets (item 07, code-level, 2026-11-28)

Found while locating the replay's shadow streaks (Ghidra, decompiler plus disassembly).

| Address | What |
|---|---|
| `0x4026D0` | device setup: `GetRenderTarget` (slot 32) → `0x006E7DA0` (backbuffer), `GetDepthStencilSurface` (33) → `0x006E7D9C` |
| `0x4034F0` / `0x403440` | create the effect textures through `0x417480` (fmt 0x15, render-target usage): `0x013DC3A0` and `0x006E8DC4`/`0x006E8DC8` at screen size (`0x6E8DE0` × `0x6E8DD0`); `0x6E8DF0` 512², `0x6E8DF4` 4096², `0x6E8DF8` 256², `0x6E8DFC` 128² |
| `0x403250` / `0x403360` | save and restore the four fixed-size textures through image surfaces around a reset (`CopyRects`, slot 28) |
| `0x4036E0` | **screen grab**: `CopyRects(0x006E7DA0, {0,0,w,h}, 1, level 0 of 0x013DC3A0, NULL)`; returns the texture. 12 callers, among them `0x553390`, `0x565D70`, `0x50C640` |
| `0x4037A0` (i) | `SetRenderTarget(0x006E8DC4[i], 0x006E7D9C)` then `Clear(colour, 0)` |
| `0x403810` (i) | returns `0x006E8DC4[i]` (the screen target's texture) |
| `0x565D70`, `0x50C640` | full-screen effects: grab → screen target 0 → blurred copies of the grab (offsets ±2 in 640×480 units, `0x563D20` / `0x564210`) → back to the backbuffer (`0x403780`) → the screen target drawn over it |
| `0x50C640` (detail) | one draw (grab + 4 offset copies, mode `0x30002`) into screen target 0, then back to the backbuffer **without** drawing it: the target is sampled later in the frame; called from `0x50CDD0` |
| `0x566B10` | grab → screen target 0 downscaled by 1..16 (one draw) → stretched back over the backbuffer |
| `0x565F70` | grab → screen targets 1 and 0 (three draws) → blended over the backbuffer |
| `0x564210` | draws the queued quads of `0x563D20` as `DrawPrimitiveUP` (slot 72, stride `0x1C`), one call per batch; sets blend (`0x403990`), the mode word via `0x404070` and texture stage 0 |

The census matches it: the grab texture gets ~1.1 copies per window and is sampled after them;
screen target 0 gets one clear and one stencil-enabled draw per gameplay window. Which effect
draws the shadow, and the stencil writer, are not proven.

## Window view (proven by the 60 Hz crash, 2026-11-25)

The first 60 Hz owner run crashed on the second look out of the apartment window. The mechanism is a
state machine whose "done" state has no handler and whose shared tail calls a render helper with an
uninitialised stack word. Evidence: WER event `0xc0000005` at `0x0015C670`, dump
`local\crash-28428.dmp`, `docs/validation/03-time-base-knobs-2026-11-25.md`.

**Correction (2026-11-29):** the shared tail is reachable from the state-1 wait as well as from
state 3, and state 3 is terminal (“pull-back finished”), not a second-look artifact. See
"Strategy A → Window view — corrected mechanism".

| Address | Kind | What | Evidence |
|---|---|---|---|
| `0x54F940` | function | Randomly enables the window-look mode (`0x010A5900`) when game state is 2 (5 %) | Decompiled |
| `0x54FCD0` | function | Disables it: `FUN_0054F6A0()`, `0x010A5900 = 0`; does **not** reset the state at `+0x410` | Decompiled |
| `0x54FCE0` | code (wrapper) | `if (0x010A5860) FUN_0054F770(); else if (0x010A5900) FUN_0054F990();` | Disassembled |
| `0x54F6A0` | function | Clears `0x010A5860` and reinitialises the view globals | Decompiled |
| `0x54F720` | function | Randomly enables the other view mode (`0x010A5860`, 20 %) | Decompiled |
| `0x54F770` | function | Other view state machine; states 0/1 handled, state ≥ 2 calls `0x55C650` with no argument | Decompiled |
| `0x54F990` | function | Window-look camera state machine; handles states 0, 1, 2 | Decompiled |
| `0x54FCB1` | code | Tail for any other state: `MOV ESI,[ESP+0xC]; PUSH ESI; CALL 0x55C650`; `[ESP+0xC]` is never initialised | Disassembly + crash dump |
| `0x54FCB6` | call site | The call that faulted; return address `0x54FCBB` | Dump stack |
| `0x55C650` | function | Scene/render helper: checks non-null and 16-byte alignment, then reads `+0xE4`, `+0xB4`, `+0xC0` | Decompiled |
| `0x55C670` | instruction | `TEST byte ptr [EBX+0xE4], 4` — the faulting instruction | Dump |
| `0x011D56A0` | object | Window-view controller singleton: `+0x408` camera object, `+0x410` state | Dump |
| `0x010A5860` | dword | Other view mode flag | xrefs |
| `0x010A5900` | dword | Window-look mode flag | xrefs |
| `0x010A5880` | dword | State-1 tick counter | Decompiled |
| `0x010A5884` | dword | Random threshold for the shake (0x5A..0xF0 ticks) | Decompiled |
| `0x010A5904` | float | View phase | Decompiled |
| `0x010A58D0`–`0x010A58DC` | floats | Camera position/scale written per tick | Decompiled |
| `0x010A5870`–`0x010A587C` | floats | Shake rotation vector | Decompiled |

At the crash the state was `3`, the mode flag `0x010A5900` was 1, and the uninitialised word was
`0xBF800000` (`-1.0f`). It passes `FUN_0055C650`'s non-null and 16-byte-alignment checks, so the
first dereference at `0xBF8000E4` faults. The state is not reset when the mode is disabled, which is
why a completed first look leaves the controller in state 3 and the second look faults.

## Strategy A: tick-rate reconnaissance (2026-11-29)

Companion to `docs/re/TICK-RATE.md`. Everything below was re-read from the installed build in this
session.

### Animation time base (Q4 answered)

The clip player has its **own** timebase, independent of the fps global and of the four existing
knobs.

| Address | Kind | What | Evidence |
|---|---|---|---|
| `0x417DF0` | function | `sgAnimeSetTimeBase(fps)`: `0xED57D8 = 1/fps`; `0xED57DC = ftol(0xED57D8 × 7680.0)`; 30 → 256, 60 → 128 | `0x417E29 FST [0xED57D8]`; `0x417E2F FMUL [0x5B7884]`; `0x417E35 CALL 0x575E30`; `0x417E3A MOV [0xED57DC],EAX` |
| `0x414E09`, `0x418C9C` | code | The only two callers pass `30.0f` (`PUSH 0x41F00000`): loop init and `sgAnimeInit` | disassembly; `get_function_xrefs 0x417DF0` returns exactly these two |
| `0x4192A0` | function | `sgAnimeStep(work)`: `work+0x34 += work+0x38` once per tick; no dt | `0x4192B5/BA/BD/C6` |
| `0x4180A0` | function | `sgAnimeSetRate(work, frames)`: `work+0x38 = ftol(0xED57DC × frames)` | `0x4180A9`–`0x4180B8` |
| `0x418D10` | function | clip select: playhead `+0x34 = 0`, step `+0x38 = 0xED57DC` | decompiled |
| `0x418E80`, `0x418570` | functions | pose evaluation at the playhead; key index `time >> 8`, fraction from the low byte | decompiled |
| `0x44ECD0` | function | actor animation events: 4-byte entries `{u16 frame, u8 type, u8 arg}` at `[obj+0x18]`; fires on playhead crossing | decompiled; previous/current frame via `0x44E5A0`/`0x417F50` |
| `0x00ED57D4` / `0x00ED57D8` / `0x00ED57DC` | dwords | animation timebase: source fps, `1/fps`, fixed-point step | |
| `0x005B7884` | float | 7680.0f (`0x45F00000`), the fixed-point scale | `read_memory` |

At 60 Hz with the stock timebase the clip advances 1.0 frame/tick = 2× wall-clock, and every
playhead-crossing event fires 2×. Candidate fix: the two `PUSH 0x41F00000` immediates become
`PUSH 0x42700000` (`00 00 F0 41` → `00 00 70 42`) when the tick is 60.

### Player locomotion (Q17)

Two mover implementations write the player object (`0x00FD5BA0` → `0x010A0F20`, stride `0x420`,
set by `0x52CD30` at `0x52CD48`). Both are indirect callbacks with no static callers, so liveness
is a runtime question.

| Address | Kind | What | Evidence |
|---|---|---|---|
| `0x52EEE0` | function | builds the move parameters: `p[0]` forward, `p[2]` turn, `p[3]` strafe; forward is **dt-normalised**: `p[0] = (1/fps) × stick × 30.0` | `0x52F222 CALL 0x55AE60`; `0x52F227 FMUL [0x010A1A00]`; `0x52F22D FMUL [0x5B7508]` (30.0) |
| `0x52D710` | function | mover B: `step = (1 + 0.3 × blend) × p[0] × 10.5`; heading `+= p[2] × 1/15` per tick | `0x52D89A FMUL [0x5C5BA8]` (10.5); `0x52D863 FMUL [0x5B7E88]` (1/15) |
| `0x534590` | function | mover A state 0: `step = (1 + blend) × p[0] × 13.0`; heading `+= p[2] × 1/30` | `0x5345DA FMUL [0x5B7E5C]`; `0x5345A9 FMUL [0x5B7E80]` |
| `0x534620` | function | mover A state 2: `9.099999`/tick gated by `0.9 < p[0]` | decompiled constant + gate |
| `0x52DE20` / `0x534AE0` | functions | the two player ticks that call the movers; publish position and model | `0x52DFA0`, `0x534D3A` |
| `0x5339D0` | function | collision/floor resolve, no dt | called at `0x52DF8F` |

At 60 Hz the walk step halves correctly; mover B's turn keeps `1/15` per tick and doubles. That is
the likely source of the 12.2 % shorter route (two turnarounds). Do not patch the global `0x5B7E88`
(13 readers); patch the `0x52D865` operand to a DLL-owned 1/30 constant if mover B is confirmed.

### Gait and footsteps (Q10 answered)

Gait is **pose-driven**, not tick-gated. There is no camera bob oscillator; the eye motion is the
animated body.

| Address | Kind | What | Evidence |
|---|---|---|---|
| `0x535760` | function | footstep trigger: foot bone (node `0x16` / `0x18`, `0x55C370`) Y minus root Y, threshold 9.0 (28.0 in states 5/6); edge-latched at `0x010A1D60` / `0x010A1D61`; plays SE `0x9C4B` (room branch `0x9C4F`) through `0x56C9B0` | `0x5357C5 FLD/FSUB/FCOMP`; `0x535818 MOV byte [0x010A1D60],1` |
| `0x530C60` | function | foot-plant smoother: `0x010A1B04 = 0.1·new + 0.9·old` per tick, added to the root node Y by `0x534AE0` | decompiled |
| `0x531BF0` | function | foot-plant correction accumulates into `0x010A1B00` per tick, no dt | decompiled |
| `0x534AE0` | function | player visual update; calls the footstep trigger and the step/turn integrator | caller of `0x535760`, `0x534590` |

Because the trigger and the bob follow the clip, fixing the animation timebase (above) fixes both.
`0x530C60` and `0x531BF0` converge 2× at 60 Hz but are cosmetic.

### The 1/30 constant is overloaded

`0x5B7E80` is **not** one “frame delta”. The 66 readers split into five jobs; the global patch to
1/60 in the existing `match_dt` knob is wrong for most of them.

| Class | Reads | Idiom | Keep 1/30 at 60 Hz? |
|---|---|---|---|
| Reference frame duration | 48 | `fps × 1/30 × N` | **yes** (yields `2N` ticks = `N/30` s) |
| Seconds→ticks | 5 | `fps × fps × 1/30` | no — needs a local 1/60 |
| True delta | 2 | `x += v × 1/30` | no — needs a local 1/60 |
| Second-denominated | 5 | compares frames against `1/fps` dt | **yes** |
| Not time | 6 | grid spacing, rows, fractions, curve terms | **yes** |

Proof examples:

| Address | What | Evidence |
|---|---|---|
| `0x515C40` | 8-frame fade budget `ROUND(fps × 0.033333335 × 8.0)`; 8 ticks at 30, 16 at 60 with 1/30, 8 at 60 with 1/60 | decompiled `0x515C75` |
| `0x518E30` | state-4 fade/loader; `0x519071` computes `2 × fps × fps × 0.033333335` = 60 ticks at 30, 240 at 60 with 1/30, 120 with 1/60 | decompiled; function created at `0x518E30` |
| `0x534590` | true delta: `obj+0x84 = param[2] × 0.033333335 + obj+0x84` | decompiled; `0x5345A9` FMUL |
| `0x567040` | film grain: 30 × 40 quad grid, row step `height × 0.033333335`; 1/60 covers half the height | decompiled; `0x567136` FMUL |
| `0x4116BB` | QPF-failure fallback in `0x411600`, not a frame constant; success path writes `1/QPF` | `0x411692 FILD qword [EDI]; FDIVR 1.0; FSTP`; `0x4116B5` only in the failure branch |
| `0x614FF0` | derived `1/(fps × scale)`, writer `0x45E830`, reader `0x45E890`; recomputed from fps | decompiled |

### Loop fade and frame counter

| Address | Kind | What | Evidence |
|---|---|---|---|
| `0x415110`–`0x4151BD` | code | fade state machine in the main loop; state 2 does `0xED5770 += 4` until `0x80`; state 3 runs the subsystem-reset batch | disassembly; `0x415148 ADD EAX,4` |
| `0x01514A` | immediate | the `4` (patch to 2 for 60 Hz: 32 ticks → 64 ticks, same 1.067 s) | |
| `0x013DC324` | dword | frame counter: exactly 2 readers (`0x53C577`, `0x53C65B` in `0x53C250`; `0x5455B7` in `0x545160`) and 2 writers (`0x42D1AC`/`0x42D1B4` increment; `0x42CD17` zero in state 0) | xrefs; `0x42CCD0` decompiled |

The two `(frame & N)` blocks in `0x53C250` are particle spawners (`0x430A40` / `0x4304F0`), not
footsteps. The masks are `0x53C57D` (`03`) and `0x53C664` (`1F`); the melee-hit spark gate in
`0x545160` is `0x5455BD` (`03`). At 60 Hz change them to `07`, `3F`, `07` to keep the wall-clock
rate.

### Window view — corrected mechanism

The crash is **not** “the second look enters state 3”. State 3 is terminal (“pull-back finished”:
the object moves from −2000 to −1200 at 15/tick, ~54 ticks). Both the state-1 wait path
(`0x54FABC`) and every state ≥ 3 (`0x54FA13`) converge on the same tail at `0x54FCB1`, which loads
the never-written `[ESP+0xC]` and calls `0x55C650`.

| Address | Kind | What |
|---|---|---|
| `0x54FCB1` | code | `MOV ESI,[ESP+0xC]; PUSH ESI; CALL 0x55C650`; `[ESP+0xC]` is never written |
| `0x54FABC`, `0x54FA13` | code | state-1 wait and state ≥ 3 paths to the tail |
| `0x54FA94` | instruction | state 2 → 3 when the object crosses −1200 |
| `0x54FC97`, `0x54FBE1`, `0x54FA94` | instructions | the only writes to `+0x410` (0→1, 1→2, 2→3); no reset anywhere |
| `0x55C65D` | instruction | `TEST EBX,EBX; JZ 0x55C828` — a null draw object returns immediately |

Candidate fix: `0x54FCB1` `8B 74 24 0C` → `31 F6 90 90` (`XOR ESI,ESI; NOP; NOP`). Signature
`8B E5 5D C3 8B 74 24 0C 56 E8` is unique at `0x54FCAD`. Safe at 30 Hz. The sibling machine
`0x54F770` has the same shape at `0x54F925`, but its own transitions cannot reach it.

### Live camera — corrected hook points

`0x42A0D0` is **one-time setup**, not per-frame camera: its only caller is `0x414DF5`, before the
loop starts. The live camera object is `0x012E3E30`; `0x012E4160` is a pointer to it, set once by
`0x55BDB6` (`0x5A9360`). Per frame `0x55BDF0` calls `0x429DF0(0x012E4160)`, which copies the view
`+0xE0` to `0xF8D590`, rebuilds the projection `0xF8D510`, and combines to `0xF8D5D0`. Callers of
`0x55BDF0` are the table-driven camera callbacks `0x4EF7C0`, `0x4EF7F0`, `0x4F2D90`, `0x54BE40`,
`0x4F70B0`. `0x41D620` fills the viewport/render block at `0x00F8D1E0` (2048×2048 extent, 512×448
size), not camera state. A camera hook for item 07 belongs at `0x429DF0`/`0x55BDF0`, not
`0x42A0D0`.

### Game-state handler map (`0x611964`)

| Address | State | What |
|---|---|---|
| `0x42CCD0` | 0 | boot/logos; zeroes frame counter `0x13DC324`; waits `0xFD5A64` |
| `0x42CD40` | 1 | menu/attract; per-tick `0x519160` |
| `0x42CDE0` | 2 | second menu screen; per-tick `0x5211B0` → `0x412EF0(0)` |
| `0x42CE40` | 3 | loader: `0x56D770(0)` start, `0x56D7A0` poll, `0x52A760` destination |
| `0x42CF10` | 4 | pre-game transition; menu overlay `0x570B80`/`0x570B90` |
| `0x42CFF0` | 5 | transitional; sounds `0xF000F1E8`/`F1E9`, `0x573370(1)` gate |
| `0x42D0E0` | 6 | gameplay; sub-state 2 calls `0x4EFB80` every tick |
| `0x42D180` | 7 | `PostMessageA(hwnd, 0x10, 1, 1)` — quit |

The gameplay event system is `0x4EFB80` with a 16-entry phase table at `0x62BC64`; scene boot is
phases 1–3 (`0x4EFA30` → `0x50DB10`, `0x5278C0`, `0x4CD060`), normal play is phase 10
(`0x4EF880`). No generic script bytecode VM was found; event data is `event_*.bin`.

### In-game menu state (2026-11-30, code-level)

| VA | Kind | Meaning | Evidence |
|---|---|---|---|
| `0x0107BF54` | int | In-game menu state: 0 playing, -1 request pending, 1 script-driven, 2 pause, 3 memo/map, 5 items, 6 options, 8 closing, 9 quit prompt | `0x4F9110` switch; the owner's 0.9.19 trace showed the state stack unchanged while these menus were open |
| `0x0107BF58` | int | Requested menu, copied to `0x0107BF54` on the next tick | written by `0x4F8BA0` (buttons), `0x4F8DD0` (script) |
| `0x0107BF5C` | code ptr | Per-tick callback while a menu is open | set by `0x4F8E40` (`0x4D0C80`) |
| `0x0107BF68` | int | Pause-menu cursor 0..4 (resume, options, memos, map, quit) | `0x4F8E90` |
| `0x0107BF6C` | int | Memo/map mode 1/2 for state 3 | `0x4F8BA0`, `0x4F8E90` |
| `0x4F9110` | function | Menu state machine, every tick from `0x4EF980` | decompiled |
| `0x4EF980` | function | Free play (state 6, step 2, sub-step 1; reached through `0x4EFB80`, which runs `0x62BC64[stack[2]]`): calls `0x4F8BA0`, `0x4F9110`, `0x4F83C0`, then each entry of the zero-terminated list `0x62BD00[0x00FD5C20]` | decompiled; state stack in tick hunt `states.jsonl` |
| `0x62BC90` | data | Entry of list 0 (`0x62BC78`) of `0x4EF980`: the gamepad vibration player `0x4F81B0`, the only pointer to it in the file. This is how a vibration plays in free play; `0x42D084` and `0x4F92B9` had 0 hits (`site_hits`, 2026-12-06). Site `tick-rumble-list` | `13-key-evidence-2026-12-05.md` |
| `0x4F81B0` | function | Vibration player, once per tick: steps the motor sequences through `0x4F80D0` (duration in ticks); the motors start only from there (`0x553CB0` → `0x406BD0`). Started by `0x4F7FE0` (player code) | decompiled |
| `0x4F8DB0` | function | `return [0x0107BF54] > 0` | decompiled |

Used by `[tick] menus` (0.9.20; `docs/validation/09-menus-2026-11-29.md`).

### World and scene (2026-12-01, code-level)

| VA | Kind | Meaning | Evidence |
|---|---|---|---|
| `0x00FD5A90` | int | Current world, 1..12 (0 at the title). Copied from the next-world request `0x00FD5AA0` at `0x4FA52B`/`0x4FA56F` | `0x46F520` returns it; `0x4F7110` clamps it to 1..12 and indexes the per-world table `0x62CCC0`; `0x4F0AC0` runs the per-world callback `0x62CDC4[world]` |
| `0x00FD5A94` | int | Scene within the world. Copied from the request `0x00FD5AA4` in `0x4F0A50` | `0x4F0AC0` passes it to the scene loader `0x52CA00`, which indexes `0x010A0A78[scene]` ("Can't find scene data. (%d)") |

Which number is which place is not mapped. The bug report key (`src/report.c`) records both, with
the player values from `docs/re/TICK-RATE.md` §5.2 and the stance trace
(`docs/validation/09-stance-2026-11-30.md`); position is `0x010A0F60/64/68`
(`docs/re/FIRST-PERSON.md`).

### Clip steps (2026-12-01, `[tick] anim_step`)

| VA | Kind | Meaning | Evidence |
|---|---|---|---|
| `0x418D55`, `0x4180AB`, `0x4180D4`, `0x4190EC` | code | The four reads of the timebase step `0xED57DC`. A clip copies it into `work+0x38` when it starts and keeps it, so a loop started during a 30 Hz load or menu kept 256 and ran 2× at 60 (escalator, ceiling fans) | `docs/validation/10-anim-step-2026-12-01.md` |
| `0x4192A6` | code | `CALL 0x418E80`, the last call in `sgAnimeStep` before `+0x34 += +0x38` | disassembly |
| `0x4184D0` | function | Second stepper; called at `0x4195DC`, `0x4195E2` (`0x419580`), `0x55AE88` (`0x55AE70`) | `get_xrefs_to` |
| `0x418480` | function | `playhead += delta` (with wrap); the delta is step-derived at `0x419610` (blend in `0x419580`) and `0x55AF4F` (synced clip, after `0x4184C0`) | decompiled |
| `0x4184C0` | function | Returns `work+0x38` | decompiled |

### Cutscene motion stream (2026-12-01, `[tick] scene_jump`)

| VA | Kind | Meaning | Evidence |
|---|---|---|---|
| `0x4F2BB0` | function | Runs a streamed cutscene; feeds blocks (`0x560230`, `0x560C40`) and steps the player | decompiled |
| `0x560860` | function | Scene motion player step, once per tick on context `0x01076CE0`: finds the two streamed 30 Hz blocks (frame number at block `+2`, triple buffer) around the frame float `+0xE0`, `frac = (frame − f0)/(f1 − f0)`, blends 16 channels through `0x560310`, then frame += `0x012E7C50` | decompiled |
| `0x012E7C50` | float | Frame step per tick, `30.0 / fps`, set once by `0x5600B0` (from `0x4F1D65`) when the player is set up; a scene set up at 30 Hz ran 2× at 60, and F7 mid-scene kept the old step. Only reader `0x560A6E` (`FLD`), redirected by `[tick] scene_speed` | `0x5600B0` decompiled, `get_xrefs_to` |
| `0x560300` | function | Returns the frame float `ctx+0xE0` | decompiled |
| `0x560310` | function | Per element: type from `0x699C48` (ids 0–15) or `0x699D08` (0x80–0x87), 12 bytes each: id, blend(target, a, b, frac), target(obj, index) | decompiled, table read from the exe |
| `0x5604C0` | function | Type 4/0x81/0x84: position lerp `0x41B9C0` (call at `0x5604DC`) plus offset `0x012E7C60` → `0x419FB0` | decompiled |
| `0x5605E0` | function | Type 1/0x80/0x83: rotation slerp via `0x41C370` → `0x421D70` (call at `0x5605FC`) → `0x41A020` | decompiled |
| `0x560B20` | function | Stream copy into the block triple buffer (`% 3`); the write the step-node watch hit first | `[debug] watch_file` run |

### World 2 dogs (2026-12-02, `[tick] dog_motion`)

| VA | Kind | Meaning | Evidence |
|---|---|---|---|
| `0x492C00` | function | Dog update callback (entity slots 6/7 in the first world 2 dog room); AI state at `slot+0x410` | `dogwatch.py` per-tick log |
| `0x48CF30` | function | Dog mover, every tick from `0x492C00`: per-clip table (stride `0x20`: frames `a`, `b`, …, total move `dx, dy, dz` at `+0x10/+0x14/+0x18`); while the clip frame is in `[a, b]` adds `(1.0 / (b − a + 1)) × d` per tick through `0x451C50`. Assumes one tick per clip frame | decompiled, `docs/validation/11-dog-motion-2026-12-02.md` |
| `0x48CFC2`, `0x48D21E` | code | `FDIVR [0x5B729C]` (1.0) in `0x48CF30`; operands redirected to `30 / rate` by `[tick] dog_motion` | disassembly |
| `0x451C50` | function | Adds a vector to the body's per-tick displacement `draw+0x38` → `+0x64..+0x6C` | decompiled |
| `0x456C60` | function | Physics step: applies the displacement once per tick (`0x4514B0` → node position, write at `0x419E11`; callers `0x4515B8` ← `0x456DAD` ← `0x46298C`), then zeroes it | `[debug] watch_file` run |
| `0x48D560` | function | Dog turn step: turns the yaw `ai+0x44` by the argument toward the target `ai+0x2c` (clamped). Callers `0x48EED3` (state 4), `0x4901B0` (state 19, 3° `0x3D567750`), `0x49241C` (state 2); 2× per second at 60 Hz. Rotation only, moves nothing (`0x48CCE0` turns it into the body rotation). `[tick] dogs` | decompiled |
| `0x492960` | function | Dog AI: per-tick timers, `switch(slot+0x410)` (state 4 `0x48EB30`, 7 `0x48FB20`, 10 `0x490EA0`, 19 `0x48FD60`, 20 `0x4901C0`, …), then `0x48CCE0`, `0x48E590` | decompiled |
| `0x48FD60` | function | Dog state 19: stands off and faces the player (`0x48D560`, 3°/tick). Timers fps-scaled (`0x55AE50`). Per tick: `rand() % 30 == 0` within 300 units → attack (`ai+0x32` = 4/8): `MOV ECX,0x1E` at `0x48FE31`, so 2× as many attacks per second at 60 Hz. `[tick] dog_attack` doubles the divisor | disassembly `0x48FE1D`–`0x48FE3A` |
| `0x48DD40` | function | Dog evade check, every tick from states 4 (`0x48F093`) and 19 (`0x48FEAE`) while the cooldown `ai+0x70` (fps × 3) is 0 and the dog faces the player: by the player's action type (`0x010A1C34`) `rand() % 10` (`MOV ECX,0xA` at `0x48DE3A`), `% 15` (`0x48DEA3`), `% 45` (`0x48DEE0`); two more draws use `fps × k` already. `[tick] dog_attack` doubles the three constant divisors | disassembly `0x48DE26`–`0x48DF2F` |
| — | note | The other `_rand` callers in the dog module (`0x48D340`, `0x4901C0`, `0x48F690`, `0x492590`, `0x492780`, `0x4921B0`, `0x490EA0`, `0x4912A0`, `0x4917E0`, `0x48F4F0`) draw once on entering or ending a state; `0x491A20` on a hit (`0x48C090`). Rate-independent | decompiled 2026-12-02 |
| `0x458B90` | function | Ground contact, every tick from `0x48C050`: probes the floor and adds a correction along its normal (gravity `1960 × dt`) to the displacement `+0x64..+0x6C` (write `0x458ED7`) | write watch 2026-12-02, decompiled |
| `0x4937A0`, `0x493CD0` | function | Dog tail chain: Verlet, gravity 19.6 and `rand()` jitter per tick; cosmetic, 2× at 60 Hz | decompiled |

### Event screen fade (2026-12-01, `[tick] screen_fade`)

| VA | Kind | Meaning | Evidence |
|---|---|---|---|
| `0x0137F98C` / `0x0137F990` / `0x0137F988` | ints | Level (0 clear … 0x80 black), target, speed per tick | `0x565CD0` |
| `0x565CB0` | function | `(target, speed)`: start a fade (89 callers) | decompiled |
| `0x565CA0` | function | Set level and target at once | decompiled |
| `0x565CD0` | function | Once per tick from `0x4EFC07` (`0x4EFBC0`): move the level toward the target by the speed (to the target when the distance ≤ the speed), draw it with `0x565970(level)` while not 0. The speed's only reader | `get_xrefs_to 0x0137F988` |
| `0x565D20` / `0x565D40` / `0x565D50` | functions | level == target / == 0 / == 0x80 | decompiled |
| `0x4CD25D`, `0x4CD2A9`, `0x4D08C8`, `0x4D0A49`, `0x4EE04E` | code | `_ftol` of a float speed `128 / (s × fps)` (or `128 / fps × 0.25`): 0 at 60 for 2.13–4.27 s fades, which never finish | `docs/validation/10-screen-fade-2026-12-01.md` |
| `0x4F4870` / `0x4F4FB0` | functions | Cinematic bars: draw / reset (top 512×51 `0x01079B98`, bottom 512×68 `0x01079B00`); their fade `0x4D2EE2`/`0x4D300B` scales with fps | decompiled; F6 call watch on `0x565840` |

### Save slot writer (2026-12-01, quick save)

| VA | Kind | Meaning | Evidence |
|---|---|---|---|
| `0x56F370` | function | `(unused, step, slot)`: the save screen's slot writer; step 0, then 1 while it returns 1 (card check, buffer `0x4FC0E0` → `0x0107CD70` 0x5A30 bytes, header `0x4FC300`, write via `0x408960`) | `docs/validation/10-quicksave-2026-12-01.md` |
| `0x4FC5B0` | function | Restores the game from the save buffer | decompiled |
| `0x56F5F0` | function | Save-count bump of the save screen | decompiled |
| `0x0107C1A0` | data | Card directory, 0x5E4 per card (`0x4FBCE0(card)` returns it): `+0x04` latest slot, `+0x20` 30 slot headers of 0x30 bytes | decompiled `0x4FC300`, `0x4FC3E0` |
| header `+0x00` / `+0x02` | word | 7 = used slot / 1 | `0x4FC300`; list `0x56FF20` dims a slot with `+0x02` != 1 |
| header `+0x04` | dword | `0x0107CD74` (play time; the list shows it as hh:mm via `0x4F7600`) | `0x56FF20` at `0x5700DD` |
| header `+0x08` | 8 bytes | `0x401010(ptr)`, a stub that returns 0 and writes nothing (a console date, unused on PC?) | decompiled; readers not checked |
| header `+0x10` | dword | Place label: `0x56F760` maps the place id `0x4D03C0()` through the pair table `0x69DB60` (ids 0..17, -1 end → 0); 0x12 when `0x013D1A54` != 0 (a cleared-game save: loading it opens a three-way choice, `0x571B40` state 100) | decompiled |
| `0x56FF20` | function | Draws the save/load slot list; per row "NN." (`0x556730(str, 0x24, y)` + `0x559E70`), then the place name as message `label + 0x12D` (`CALL 0x50B580` at `0x5700C5`, ESI = header, EBP = slot), then the play time | disassembled; site `dev-quicksave-label` |
| `0x556730` / `0x559E70` | functions | String drawer: `0x556730(ascii)` parses into one of four 0x100 glyph buffers (`0x5560F0`; `\h` = half-width, backslash codes, and a raw lowercase `e` is an end code, `CMP AL,0x65` at `0x556164`), `0x559E70(buffer, x, y)` draws it. Glyph codes below `0xE0` are the proportional font of the place names (`0x100 - c`, space 0, what the parser gives after `\h`); plain letters become fixed-width cells (`c + 0x13B`, `0x555CD0`). `0x50B580` calls `0x5573D0(0)` after its draw | disassembled; `docs/validation/11-quicksave-osd-2026-12-02.md` |

### Holy Candle (2026-12-02, `[fixes] candle`, `[tick] flame`)

| Address | Kind | Meaning | Evidence |
|---|---|---|---|
| `0x540110` | function | Place-candle action (called from `0x540320`, player action `0x539030`): when Henry's clip frame (`CALL 0x417F50` at `0x540245`) is 28 it places the candle, frees the hand candle and clears `0x010A40B0`; the next line passes `0x010A40B0` to `0x55C3B0`, which reads `[ptr + 0xE0]` | crash log, disassembled; `docs/validation/11-candle-2026-12-02.md` |
| `0x010A40B0` | data | The candle held in Henry's hand (NULL once placed) | `0x540110` |
| `0x53FAC0` | function | Draw callback of a placed candle (set by `0x53FDC0`): flame/glow through `0x545AE0(pos, draw+0xF4, ...)`, then `draw+0xF4 = 0x545A50(draw+0xF4 + 1)` (`CALL` at `0x53FCEB`); burn-down `draw+0xF0` advances by `0x55AE60` (seconds) | decompiled; site `tick-flame-candle-call` |
| `0x545AE0` | function | Draws a flame: sprite `index % 48` from `0x6977A0`, glow `index % 3` from `0x697AA0` | decompiled |
| `0x545A50` | function | Next flame frame: wraps the index with random jumps | decompiled |
| `0x013D6E60` | data | 20 scene-flame entities; `0x508390` calls the step `0x5461D0` per tick (`CALL` at `0x508399`: glow `+0x10` += 1, flame `+0x14` = `0x545A50(+0x14 + 1)`), `0x5083E0` their draw `0x546200` | decompiled; site `tick-flame-scene-call` |

### World 2 ghosts and the life drain (2026-12-02, `[tick] ghost_attack`)

| Address | Kind | Meaning | Evidence |
|---|---|---|---|
| `0x4B2C30` | function | Ghost update callback (entity slots 5/7 in the world 2 subway room, `[debug] entities`) | entity census |
| `0x4B2A60` | function | Ghost step: timers `+0x34`/`+0x38` -= dt (`0x45E890` = `0x614FF0`), state handler from `0x616FB0[state]`, velocity damped by `0x614FF4^8` (`0x614FF4` = `1 / (1 + dt)`, `0x45E830`); movement through `0x451C50` with speed × dt. Speed per second measured the same at 60 and 30 Hz | decompiled; `ent:` log 2026-12-02 16:08 |
| `0x616FB0` | table | 18 ghost state handlers (`0x4AD9C0`, `0x4AFE90`, `0x4B04D0`, …, `0x4AE830`); several were not functions in Ghidra (`0x4AE5E0`, `0x4B23A0`, `0x4B2660` created) | memory |
| `0x4215D0` | function | `rand() / RAND_MAX` (`_rand` at `0x5771A6`) | disassembly |
| `0x4AD983`, `0x4AE744`, `0x4B02A4`, `0x4B08CF`, `0x4B0AEF`, `0x4B252A` | code | Per-tick ghost rolls `0x4215D0() < p` (p = 0.01, 0.001, 0.001, 0.001…0.005, 0.001, 0.001): sound, behaviour switches, and in `0x4B04D0` sub 1 the choice of action 0/1/2 (`0x44EFC0`/`0x44F250`) once its timer ran out. Sites `tick-ghost-roll-*` | decompiled |
| `0x4216D0` | function | Per-tick damped spring `v = (noise + v − (x − target)·k)·d; x += v`; 37 callers (ghost scale/flicker `0x4AD770`, `0x4AD800`, head turn `0x4AD3F0`, …). Runs 2× per second at 60 Hz; not patched | decompiled |
| `0x52D0B0` | function | `(player, amount)`: HP −= amount × (0.9 + 0.2·rand) / defence (`0x010A0F30`); 0 → dead | decompiled |
| `0x539156`–`0x5391C4` | code | Life drain in the player tick `0x539030`: `0x010A1E90` += 1/fps (`0x55AE60`); at 5.0 s it resets and calls `0x52D0B0` with fps × the per-tick drain × 5 (capped at 50). Seconds-based: owner's report shows drops 5 s apart at both rates | disassembly; report 2026-12-02 16:08:57 |
| `0x52D1D0`, `0x52D290` | functions | Heal by an amount / by an item (capped at `0x010A0F4C`) | decompiled |

### Flame entities and looping scenes (2026-12-02, `[tick] flame`, `[tick] scene_lock`)

| Address | Kind | Meaning | Evidence |
|---|---|---|---|
| `0x5461D0` | function | Flame step (`draw+0x10` += 1 glow, `draw+0x14` = `0x545A50(+0x14 + 1)` flame). Besides the call at `0x508399` it is an entity update callback: 10 candle slots (5–14) at the rock in world 3 scene 6, called by the slot walker `0x553850`; the pointer `D0 61 54 00` is in 58 places in the data (`0x664590`…`0x67E228`). Entry sites `tick-flame-entity-jmp-op`/`tick-flame-entity-jmp` | slot scan; byte search |
| `0x546200` | function | Flame draw: `0x545AE0(draw, +0x14, +0x10, 0x80, …)` | decompiled |
| `0x560310` | function | Scene channel dispatch: per channel id, table `0x699C48` (ids < `0x80`) or `0x699D08`; when the header version `0x012E7C70` (header `+2`, set by `0x5607F0`) is 0, ids > 12 become `id + 0x73` (13 → `0x80`). Version 1 occurs in the scene archives (`demo\*.sh4`, 19 of 20 headers found by a byte scan) | decompiled; data scan |
| `0x560660` | function | Channel type 13 (version ≥ 1): rotation blend `0x41C6C0(out, short a[4], short b[4], frac)` (`CALL` at `0x56067C`; ×1/32768, then the slerp `0x421D70`). Site `tick-scene-jump-rot16` | disassembly |
| `0x4F2BB0` | function | Runs the scene motion player `0x560860(0x01076CE0)` while `0x4F22A0() == 0`; at the last frame either restarts the scene in `0x010775E0` or ends it (`0x4F26F0`). In world 3 scene 6 a scene of ~89 frames loops during normal play | decompiled; live read of `0x01076DC0` |

### World 2 wall enemies (2026-12-02, `[tick] wall_attack`)

The enemies that come out of the walls along the escalator (world 2, scene 13).

| Address | Kind | Meaning | Evidence |
|---|---|---|---|
| `0x49D0C0` | function | Wall enemy update callback (21 slots, 5–25, in world 2 scene 13) | `entlog.py` per-tick log `local/wallmen-2026-12-02.csv` |
| `0x49C030` | function | Runs the state handler `0x616980[slot+0x410]`, then fades `+0x04` by dt (`0x45E890`) | decompiled |
| `0x616980` | table | State handlers: 0 `0x49C0F0`, 1 `0x49C250`, 2 `0x49D270`, 3 `0x49D4C0`, 4 `0x49D9A0`, 5 `0x49DC50`, 6 `0x49DD50`, 7 `0x49DF30`, 8 `0x49E050`, … (2, 3 and 6 were not functions in Ghidra; created) | memory |
| `0x49D270` | function | State 2, hidden in the wall. Every tick: sub-state 2 (player out of reach) `rand < 0.01` → state 3 (`0x49D305`); sub-state 1: player < 360 units → 5; 360–700 and `rand < 0.1` (`0x49D3E0`) → 4 if `0x49C960`, else 5; otherwise `rand < 0.003` (`0x49D3FF`) → then a single `rand < 0.5` (`0x49D411`) picks 3 or 5. Log: state 2 lasted median 0.83 s at 60 Hz, 1.37 s at 30 Hz. Sites `tick-wall-roll-*` | disassembly |
| `0x49D4C0` | function | State 3, out of the wall: timer `+0x00` -= dt (`0x45E890`), seconds-based; log median 6.1 s at 60 Hz, 6.0 s at 30 Hz | decompiled; log |
| `0x49E050`, `0x49C9E0` | functions | State 8 and a hit reaction: their rolls are made once per event, not per tick | decompiled |

### Sway spring and world 4 peephole creatures (2026-12-02, `[tick] spring`)

The stick-like creatures seen through the peephole in world 4 (scene 3).

| Address | Kind | Meaning | Evidence |
|---|---|---|---|
| `0x4216D0` | function | Damped spring with a random kick, cdecl `(x*, v*, target, amp, shape, stiff, damp)`: `v = (v + 0x421680(-amp, shape) - (x - target) x stiff) x damp; x += v`, returns x in ST0. Stepped once per tick, no dt. 25 callers, most of them in enemy code `0x469xxx`–`0x4C2xxx`. Sites `tick-spring-jmp-op`, `tick-spring-jmp` | disassembly; `docs/validation/11-spring-2026-12-02.md` |
| `0x421680` | function | Random kick: magnitude in [0, \|a\|] shaped by `b` (`0x4215D0`), sign random when `a < 0` | decompiled |
| `0x4AD030` | function | Peephole creature update callback (4 slots in world 4 scene 3, state 5); state table `0x616B80` (0 `0x4AC1F0` … 6 `0x4AC850`) | `entlog.py` snapshot; memory |
| `0x4AC930` | function | Creature sway: work `*(*(slot+0x408)+0x24)` (`0x45B690`); springs height `+0x78/+0x7C`, sway `+0x80/+0x84`, angle `+0x88/+0x8C` (sum `+0x90`); parameters `+0x60`, `+0x6C`, `+0x70`. Height x 0.95 per tick (`0x4ACA49`, `[0x5B7DB4]`) when more than 400 from the player; four node points (`+0x08`..`+0x5C`) follow by 0.2 per tick (`0x4ACC47/58/6B`, `[0x5B7460]`). Sites `tick-spring-decay`, `tick-spring-follow-*` | disassembly |
| `0x45DF80` → `0x45D6C0` | functions | Builds an 8-corner box around the model and tests it (`0x468CB0`, likely visibility); `0x4AC930` writes the bones only when it returns 0 | decompiled |

### Apartment world slugs (2026-12-03, `[tick] slug`)

The slugs crawling on the floor of a room in world 6 (scene 5).

| Address | Kind | Meaning | Evidence |
|---|---|---|---|
| `0x48BD30` | function | Slug update callback (10 slots in world 6 scene 5). Calls the state handler `0x48BC30`, the body chain `0x48A080`, then `0x48A370`, `0x48A530` | `entlog.py` log `local/slugs-2026-12-03.csv`; disassembly |
| `0x489960` | function | State 1. Sub-state 0 crawls (`0x4896B0`) and rolls `0x4215D0() < 0.002` per tick (`0x489A6E`, `[0x5BAA90]`) to start sub-state 1, a pause of 1–3 s in `+0xA0` counted with dt (`0x45E890` = `[0x614FF0]`). Site `tick-slug-roll` | disassembly |
| `0x4896B0` | function | Crawl: turn spring `+0x88/+0x8C` and speed spring `+0x98/+0x9C` (`0x4216D0`, damp 0.9, stiff 0.1). Turns the body by `+0x88` every tick (`0x421B30` at `0x48980D` → `0x45DB60`); tail factor `+0xA4` ± 0.05 per tick (`0x4898DB`, `0x4898F8`, `[0x5B7DB0]`), capped at 0.7; moves by speed × `+0x94` × dt (`0x451C50`). Sites `tick-slug-turn`, `tick-slug-ramp-*` | disassembly |
| `0x48A080` | function | Body chain: four points (`work+0x20`.., 16 bytes apart) follow their targets, `p = t + (p - t) x f`, `f = +0xA4` (× 0.5 when `+0x90`). Only caller `0x48BD66`. Site `tick-slug-tail` | decompiled |
| `0x421B30` | function | Axis-angle to quaternion `(out, axis, angle)` | decompiled |
| `0x47581D`, `0x475B18` | code | The same ± 0.05 ramp on `+0x60` in the crawler `0x476170`, see below | byte search |

### Crawler `0x476170` (2026-12-04, `[tick] crawler`)

An enemy built like the slugs; which one it is has not been seen. 6 slots in world 2 scene 1
(`local/hunt/2026-12-04_001850`). Read from the code, not tested in game.

| Address | Kind | Meaning | Evidence |
|---|---|---|---|
| `0x476170` | function | Update callback. Calls the state handler `0x4760E0` (EAX), `0x475E10`, then the body chain `0x475BC0` (EAX, `CALL` at `0x476198`). The first one also steps the group's speed spring `0xFD0F18` | disassembly |
| `0x4755E0` | function | State 1, crawling: `0x4215D0() < 0.002` per tick (`0x47564D`) starts a pause of 1–3 s in `+0x58` counted with dt; turn spring `+0x50/+0x54`, speed spring `+0x58/+0x5C`; turns by `+0x50` per tick (`0x475766`); follow factor `+0x60` ± 0.05 per tick (`0x47581D`, `0x47583A`); moves by speed × dt (`0x451C50`) | disassembly |
| `0x475900` | function | State 2 and up, towards a target: the same turn (`0x475A5E`), ramp (`0x475B18`, `0x475B35`) and step | disassembly |
| `0x475BC0` | function | Body chain (entity in EAX): four points at `work+0x10`.., `p = t + (p - t) x f`, `f = +0x60`. Only caller `0x476198` | disassembly |
| `0x44E300` | function | 1 while the playhead is more than half the clip length away from the clip's frame `+0x10`, or when no clip plays | disassembly |
| `0x451B90`, `0x451BD0`, `0x451BF0` | functions | Bits 0, 1 and 2 of the collision flags `+0x90` of the object at `*(slot+0x408)+0x38` | disassembly |

### Room 302 hauntings (2026-12-04, `[tick] haunting`)

| Address | Kind | Meaning | Evidence |
|---|---|---|---|
| `0x010A5100` | data | 15 hauntings × `0x40`: position `+0x10`, strength `+0x20` (float, 10000 at the start), candle damage `+0x24`, state `+0x28` (1 active, 2 gone), age in ticks `+0x2C` | disassembly; read live (`docs/validation/11-haunting-2026-12-04.md`) |
| `0x697C50` | data | Their table, 15 × `0x50`: position `+0x00`, radius `+0x28`, scene mask `+0x2C`, level `+0x30`, name `+0x34` (Japanese). 0 crack in the wall, 1 window, 2 right window (moved with 1), 3 picture, 4 sofa, 5 superintendent, 6 ghost, 7 telephone, 8 wall doll, 9 television, 10 figure, 11 shoes, 12 clock, 13 lump of flesh in the fridge, 14 blood from the tap | file bytes |
| callbacks | functions | 0 `0x548310`, 1 `0x54AC50`, 3 `0x549A70`, 4 `0x54A7E0`, 5 `0x54A220`, 6 `0x5493A0`, 7 `0x549600`, 8 `0x548950`, 9 `0x54A930`, 10 `0x549C40`, 11 `0x549FE0`, 12 `0x546D60`, 13 `0x548F20` and `0x549150`, 14 `0x54A380`; the index is work `+0x18` | `local/hunt/2026-12-04_190654` |
| `0x5480F0` | function | Haunting update, per tick in the room: candle damage (`0x53A8D0` × 100), then `0x547CB0` for each (`CALL` at `0x548249`); ends with `0x010A50F8` = play time | disassembly; live |
| `0x547CB0` | function | Aging (index in EDX, ticks on the stack): past 9000 the strength falls 3.333 per tick; at 0 state 2, and `0x010A5620` += 1 when the candle damage reached 3000, else `0x010A50F4` += 1 | disassembly |
| `0x547D80` | function | On entering: time away (`CALL 0x4F75C0` at `0x547D93`), 90 % to try one new haunting after 1800 ticks; starts it with `0x5476C0` | disassembly |
| `0x548600`, `0x549910`, `0x54A6B0` | functions | The dolls' own update callback (states at `0x548854`), and the draw callbacks of the picture and the sofa. All three count per tick | disassembly (`docs/validation/11-haunting-2026-12-04.md`, "The other hauntings") |
| `0x54AC50` | function | Update callback of the two living room windows that rattle (haunting 1, world 1 scene 1), installed at `0x54AF4E`/`0x54AFF4`: state 0 picks a wait of 8–191 ticks, 1 counts it down and plays `0xC6D9`, 2 steps a table of heights (`0x698348`, `0x698368`), one entry per tick. Sites `tick-haunting-hop-*` | disassembly; `local/hunt/2026-12-04_190654` |
| `0x547300`, `0x547380` | functions | Cleared / (cleared + faded + active), 1.0 when there are none; 1 when that is below 0.8 (read by `0x4CEDD0`, `0x4CEE00`, probably the ending) | disassembly |
| `0x419500` | function | Starts a clip crossfade (work, seconds): step `+0x10` = 1 / (seconds × 30.0), weight `+0x0C`; `0x419580` adds the step once per tick. Callers `0x44F20A`, `0x44F295`, `0x487F09`, `0x55B9BD`, `0x55BBBC` | disassembly |
| `0x00FD5BD0` | dword | Play time in ticks (`INC` at `0x4EF9E4`); `0x4F75C0` returns it, `0x4F75D0` divides it by fps | disassembly; live |
| `0x470050` | function | Enemy type record: `0x615348 + type × 16` (update, two callbacks, draw); table from `0x615358` (type 1). 1 crawler, 2 peephole creature, 4 `0x4ABF80`, 5 wall enemy, 9 slug, 10 dog, 11 ghost, 14 large victim ghost `0x47DBA0`, 16 Walter `0x4A4D60`, 17 `0x4C1340` | disassembly; `docs/validation/12-final-fight-2026-12-05.md` |
| `0x4A4D60` | function | Walter (enemy type 16): state table `0x616A20` (20 states); timers per second; state 1 `0x4A2450` rolls per tick (`0x4A250B`, `[tick] enemy_rolls`). Placed twice in world 9 scene 2 (records `0x679EA4`, `0x679EE0`) | disassembly; same file |
| `0x44B110` | function | Eileen's update in the last fight (world 9 scene 2; installed by `0x44B3B0`, event record `0x679FDC`): state 2 waits 300 ticks (`0x447240`), state 3 walks (`0x449A60`) from z = 2800 to 650, from state 4 an animation. `[tick] walkers` | disassembly; `docs/validation/12-second-round-2026-12-05.md` |
| `0x4ED000` | function | Update of Cynthia while she walks with Henry at the start of world 2 (owner, 2026-12-06: recorded in world 2 scenes 1 and 2 on the first visit, `13-key-evidence`; installed by `0x4ED2D0`, also called once from the world 2 scene handler `0x4FA7A0` in scene 21 when bit 7 of `0x013D80C6` is set; not seen in the owner's second visit), built from Eileen's parts: `0x4EB960` start of a tick, `0x4EC130` walk, `0x4EBE30` idle, `0x4EC610` turn, `0x4EC910` hit; work `+0x190` speed, `+0x210` last state, `+0x228` idle ticks. `[tick] walkers` | disassembly; same file |
| `0x53C250` | function | Grab: state `0x010A1148` (1 = held), timer `0x010A1150` in seconds, last stick values `0x010A3330` / `0x010A3334`; started by `0x53ED20`. `[tick] grab` | disassembly; same file |
| `0x53A8D0` | function | Saint Medallion: wear and damage to a ghost per source and tick; result × 1.5, or × 4 in world 1; floor 0.01. `[tick] medallion` | disassembly; same file |
| `0x615A88` | table | Large victim ghosts (type 14, `0x47DBA0`): state n at `+4n`, 21 states (4 `0x47CD20` attack roll, 11 `0x47A0C0` fly to a point, 19 `0x47A760` pinned) | `docs/validation/12-ghost-orbit-2026-12-05.md` |
| `0x485E60` | function | Shared ghost mover (sub-states 0–8); sub-state 3 `0x485590` flies to work `+0x10` until within `[params+0x14]` in 3D; parameters `0x615A08` for type 14 (turn π rad/s, radius 200). An unreachable point gives an endless circle | same file |
| `0x485F20`, `0x485F90` | functions | Ghosts hide in a wall and come out; parameters through `0x00FD0F2C` and `0x00FD0F28` | disassembly; same file |
| `0x4FE510` | function | Third-person camera: speed towards a goal; the height part uses d/dt as a gain. `[tick] camera` | disassembly; same file |
| `0x4FFDA0` | function | First-person look-at, 10 % of the rest per tick; ends at about 0.3° (`0x4FFD60` compares radians × 1000 with ±5). `[tick] look_at` | disassembly; same file |
| `0x432FE0` | function | Screen filter levels `0x00FCA120`…`128` step by 1 to the targets `0x00FCA114`…`11C`, then draw (`0x432F60`); `0x432EE0` sets the targets | disassembly; same file |

### Giant head in the hospital (2026-12-03, `[tick] giant_head`)

World 7, scene 20.

| Address | Kind | Meaning | Evidence |
|---|---|---|---|
| `0x4E2EB0` | function | Update callback of each eye (2 slots): aims at the player and adds a new random yaw and pitch on every call (± 0.1 rad, on one call in four up to ± 0.4); no time step, no state. Sites `tick-giant-head-*` | disassembly; `docs/validation/11-giant-head-2026-12-03.md` |
| `0x4E2D40` | function | Sets an eye up: two models, position, scale 1.1 | disassembly |
| `0x4E30F0` | function | The head's sound `0xC931`: started once (`0x56CA70`), then updated every tick (`0x56CD50`) | decompiled |

### Eileen (2026-12-04, `[tick] eileen`)

Entity slot callback `0x44ADE0`, installed by `0x44B5B0`. `work` is `*(slot+0x408)`, which is the slot
itself. Several helpers take `work` in ESI or EAX.

| Address | Kind | Meaning | Evidence |
|---|---|---|---|
| `0x44ADE0` | function | Update: `0x445D50`, then decisions (`0x44A520`, `0x43EC40`, `0x43FAB0`, `0x43F790`, `0x44D050`, `0x44C320`, `0x44A820`, the state handler from the table at `0x44AFB0`), then voice `0x44C3E0`, mover, animation, sounds, export. Sites `tick-eileen-entry*` | disassembly; `docs/validation/11-eileen-2026-12-04.md` |
| `0x445D50` | function | Start of a tick (ESI = work): last position `+0x1B0`, last speed `+0x1D0`; resets speed `+0x190` and request `+0x212`; `+0xA4` += 1; `+0x30C` −= 10 | disassembly |
| `0x441AE0` | function | Mover: position += direction `+0x180` × speed `+0x190`, collision, height at most 8 per call, facing from heading `+0x170`. Site `tick-eileen-move` (`CALL` at `0x44AF92`) | decompiled; tick hunt |
| `0x4473A0` | function | State 3, walking: turns at most 0.08 rad, ramp `+0x230` ± 0.05 / 0.01 / 0.1, speed up to 19 | decompiled |
| `0x4470D0` | function | Changes her state (`slot+0x410`) unless `+0x354` is still counting down from 5 | decompiled; state switches 2.00 × at 60 Hz |
| `0x43FAB0` | function | Health (`*work`, `0x010A1348`) and condition `+0x08`: a counted part up to `0x43FBBC`, then haunting with `1/fps`. Sites `tick-eileen-health*` (`0x43FBBF`) | disassembly |
| `0x43EC40` | function | Hits from her collision object `+0xD0`: kind `+0xB4`, attack `+0xD4`, the same enemy ignored for 90 ticks (`+0xE0`) | decompiled |
| `0x44C3E0` | function | Her voice line: state `+0x302`, ticks `+0x304`, subtitle through `0x4D1E30` and `0x4D1E50` on every tick. Line `+0x308`: text bank, text, voice, then the tick limit (`+0x0C`, counted from the start of the text) and the lines left (`+0x0E`) | decompiled |
| `0x4EAC70`, `0x4EAFC0` | functions | Update callbacks of the water prison wheels: rotation × a turn of `0x4EAB20()` rad per tick (±0.0491 turning, ≤ 0.0061 random blocked, 0 stopped) | disassembly; `0x4EAC70` measured, `docs/validation/12-water-wheel-2026-12-05.md` |
| `0x614B10` | table | The 16 blood texts Eileen reads (`0x44CD60`), stride 0x30: text place, her place, scene `+0x20`, text number `+0x24`. Lines in `0x614510`, or `0x614830` when `0x43E930` is 2 or 3 | disassembly, `docs/validation/11-eileen-voice-2026-12-04.md` |
| `0x445A00` | function | Copies her position, heading, speed and health percent to `0x010A1C40`…`0x010A1D04` for other code | decompiled |

### Voice-synced subtitles: the apartment radio (2026-12-02, `[tick] voice_sync`)

| Address | Kind | Meaning | Evidence |
|---|---|---|---|
| `0x4D1F60` → `0x4D1E70` | function | Line stepper, once per tick from `0x4EF66A`: table `[0xFD1A94]` of `{short bank, short id, float seconds}` (radio table at file `0x21935C`: bank 4, ids `0x174`… with 5.75/5.0/4.5/3.5/4.0 s), index `0xFD1A98`, counter `0xFD1A9A` += 1; shows the line with `0x50B2A0(bank, id)` every tick and steps when the counter reaches `fps × seconds` | disassembly; `trace:` 2026-12-02 17:07 |
| `0x4D9D70` | function | Voice sync: reads the voice position with `0x56C2D0` (1/100 s) and seeks the table with `0x4D2040` (index, counter = `fps ×` the remaining seconds) | disassembly |
| `0x40D390` | function | thiscall (`this = 0x6E8FD8`, arg voice): play position in 1/100 s = `count × 100 / 30` (`0x88888889` magic), the count per voice at `0x7E21A8` / `0x7DC538` counting game ticks. Only reader: `0x4D9D70` via `0x56C2D0` → `0x5698A0` → `0x40BB90` (`CALL` at `0x40BB9A`). At 60 Hz the counter went +2 per tick from the second line and the broadcast stopped early. Site `tick-voice-position-call` | trace, disassembly |
| `0x54F3B0` | function | Another apartment entity (counter `0x010A5840`, lines `0x196`–`0x19A` at `fps × 1/5/9` s); fps-correct; not the radio broadcast (its counter did not move during one) | decompiled; trace |

## Not proven

* What value `0x6E7DAC` receives at init (written from EBP at `0x403108`; no other writer) and
  whether it is ever 0 in the owner's setup. `0xECB324` has no writer that stores a nonzero value,
  so the `0x4151D9` double-step branch is unreachable in this build; `0xECB218` is then dead too.
* Whether stock 30 Hz reaches window-view state 3 (it depends on the look length); the crash itself
  is fixed by the `0x54FCB1` candidate.
* Which player mover the slot calls (`0x52D710` vs `0x534590`); the 12.2 % route delta is strong
  but indirect evidence for mover B.
* Whether the head-bob cadence is entirely the animation timebase or a separate oscillator (Q10).
* The exact local patches for the 2 true-delta and 5 seconds→ticks readers of `0x5B7E80` (Q22).
* The RNG policy, the audio trigger paths, and the cutscene/event phase mapping (Q19–Q21).
* The remaining 13 readers of `0x5B7E88` (1/15) if mover B is ever fixed at the source.
