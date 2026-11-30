# UI ticks: the eye, the HP bar, the window knock, and the §4 counters (2026-11-29)

Status: **static pass, read-only.** Build 1.0.0.1 (GOG), sha256 `1f846769…6833`. This file answers
"what are the counters listed in `docs/re/FIRST-PERSON.md` §4, and can they be retimed?", and adds
the first HUD element in this map that provably runs on a **per-call counter** — the pulsing
first-person icon at `0x4F4B50`, the best current candidate for the interaction eye.

Companion files: `docs/re/FIRST-PERSON.md` §4–§5 (candidate list), `docs/re/BINARY-MAP.md` (module
map), `docs/re/TICK-RATE.md` (strategy A). Nothing here is in `data/sites.json`; every patch below is
a **candidate** and none has been run in the game. Only this file was written.

## 0. Answer in one table

| Counter | Site | Kind | Increment | Threshold / wrap | What it drives | Eye / HP bar / knock? |
|---|---|---|---|---|---|---|
| `0x010A1E2C` | `0x53CB6F` | integer | `+1`/tick while `player+0x214 == 3`; **reset to 0** otherwise (`0x53CB77`) | tested at `== 1`, `== 2`, `< 2`; no wrap | player action wind-up: clip-rate `0.9`/`0.75` (`0x010A12F0`), `player+0x240 = 2`, examine-box width ×1.2 | no — tick-counted *action transition* |
| `0x010A5020` | `0x544181` | integer | `+1`/tick only on a tick where `0x010A4FC4 == 0` (cleared first) | **no threshold, no wrap** — monotonic tick stamp; compared for *equality* with `0x010A5024` | interaction message bookkeeping (`0x544470`, `0x5448C0`, `0x545160`) | no — a one-tick guard, nothing to retime |
| `0x010A50F4` / `0x010A5620` | `0x547D6D` / `0x547D76` | `int` mirrors of `short` **save fields** | `+1` once per character-depletion event, not per tick | none | persistent status counters (`save+0xB8`/`+0xBA`), loaded by `0x547460`, stored by `0x5475A0` | no — not clocks |
| `0x010A5840` | `0x54F446` | integer | `+1`/tick in the room-302 view controller's state 1 | `== fps`, `== 5·fps`, `== 9·fps`; waits at `10·fps` / `6·fps`, **all from `0x55AE50`** | message IDs `0x196`–`0x19A` (`0x50B1C0(4,id)`) | no, and already wall-clock correct with `fps_global = 60` |

Three more per-tick animations were found in the same code and **are** 2× at 60 Hz:

| Element | Site | Increment | Threshold | Drives | Patch |
|---|---|---|---|---|---|
| `0x010A5880` | `0x54FAA9`–`0x54FAB1` | `+1`/tick | random `rand%150 + 90` = 90..239 ticks, set once at state 0 in `0x010A5884` | room-302 window-view wait, then shake/pull-back (`0x54F990`) | **clean 26-byte rewrite** at `0x54FC8A` (§4.1, verified unique) |
| `0x01079AF0` | `0x4F4F99` | `+1` **per call** (no fps term) | period 24 calls via `sin(counter·π/12)` | the pulsing first-person HUD icon at `(117,74)`, 40×48, sheet `0xF004F1DF` cell `(0xD0,0)-(0xF8,0x30)` — **candidate for the interaction eye** (§3.2) | operand patch at `0x4F4D4F` → DLL-owned `π/24` (§4.2) |
| `0x010A5904` | `0x54F90C` | `(tick delta) × 0.0001` | sine phase, no wrap | second room-302 view (`0x54F770`) sway | operand patch at `0x54F900` → DLL-owned `0.00005f` (§4.3) |

The low-HP bar is **still unattributed** (§3.4). The window-knock rate is most likely one of the two
window-module schedules above, or a per-tick animation inside the knock's own callback; nothing was
proven for the knock itself (§3.5).

## 1. Method

Ghidra MCP on `/SH4/SILENT HILL 4.exe` (7 774 functions). For each counter: `get_xrefs_to` to
separate writers from readers, `decompile_function` the containing function, then
`disassemble_bytes` at every read, because the decompiler hides immediates passed through shared
registers (`MOV EBX,2` … `CMP EAX,EBX`). File bytes, RVAs and masked signatures were checked against
the installed exe with a one-off masked-regex reader: `file offset = VA − 0x400000 − section delta`
(`.text` `0xE00`, `.rdata` `0x1A00`, `.data` `0x2600`). Every signature quoted below is unique in the
whole file (hit count given).

## 2. The §4 candidates

### 2.1 `0x010A1E2C` — player action-state dwell counter

`FUN_0053CB50`, reached from the player action functions `0x540C00`, `0x540930`, `0x53D190`,
`0x53AF90`:

```
0053CB5D  8B 8E 14 02 00 00      MOV  ECX,[ESI+0x214]      ; player state
0053CB64  B8 03 00 00 00         MOV  EAX,3
0053CB6B  3B C8                  CMP  ECX,EAX
0053CB6D  75 08                  JNZ  0x53CB77
0053CB6F  FF 05 2C 1E 0A 01      INC  dword ptr [0x010A1E2C]     ; +1 per tick in state 3
0053CB75  EB 06                  JMP  0x53CB7D
0053CB77  89 3D 2C 1E 0A 01      MOV  dword ptr [0x010A1E2C],0   ; reset outside state 3
0053CB7D  89 86 14 02 00 00      MOV  [ESI+0x214],EAX            ; state := 3
```

It is "ticks since the player entered action state 3" and is consumed as a two-tick window:

| Consumers (VA) | Test | Effect |
|---|---|---|
| `0x540952`, `0x53D1C2`, `0x53AFDB` (`83 F8 01`) | `CMP EAX,1` | `[0x010A12F0] = 0.9f` (clip rate ×0.9) |
| `0x540963` (`83 F8 02`), `0x540C6B`, `0x53D1DD`, `0x53AFF1` (`CMP EAX,EBX/EDI`, reg = 2) | `CMP EAX,2` | `[0x010A12F0] = 0.75f` (clip rate ×0.75) |
| `0x540C09`–`0x540C16`, `0x540CD5`, `0x540DFB`, `0x53D3F5`, `0x53B054` | `< 2` | gate: only runs during the first two ticks of the action |
| `0x53CC73`–`0x53CC85` (`MOV EAX,2`) | `== 2` | `player+0x240 = 2` (else `0x537AA0` returns 1/2 from a 150.0 height test) |
| `0x543CC2`–`0x543CD2` (`83 F9 02`) | `== 2` | examine-message box width `= FUN_004FE1A0() × 1.2`, cap 180.0 |

At 30 Hz the wind-up is 66 ms, at 60 Hz 33 ms; the examine box widen (`0x543C70`) is a UI element
that is tick-counted.

**Not safely patchable with immediates.** `MOV EBX,2` / `MOV EDI,2` are shared with the clip select
(`SUB EAX,EBX / JZ` picks clip `0x24` over `0x23` from `[0x010A1160]`, `0x540C1E`), and `0x53CC79
MOV EAX,2` is also the value stored to `player+0x240`. Doubling them breaks the clip select or the
reach value. Safe per-site edits (`0x540952`, `0x540963`, `0x53AFDB`, `0x53AFDE`, `0x543CD2`) cover
only part of the window. Recommended: a DLL half-rate freeze — on odd frames, decrement
`0x010A1E2C` after the tick (0,1,1,2,2,…) — or leave it (the wind-up is a transition, not a cadence).

### 2.2 `0x010A5020` — interaction tick stamp

`FUN_00544170` (whole function):

```
00544170  8B 0D C4 4F 0A 01   MOV  ECX,[0x010A4FC4]
00544176  33 C0               XOR  EAX,EAX
00544178  3B C8               CMP  ECX,EAX
0054417A  A3 C4 4F 0A 01      MOV  [0x010A4FC4],EAX      ; always cleared
0054417F  75 06               JNZ  0x544187
00544181  FF 05 20 50 0A 01   INC  dword ptr [0x010A5020]
00544187  C3                  RET
```

It advances only on a tick where the flag was already 0 and never resets. `0x544470`/`0x5448C0`
snapshot it into `0x010A5024` when they build a message object, then compare for **equality** to know
"no tick has passed yet" (a one-tick guard; `0x545160` does the same before its melee-spark gate).
Callers of `0x544170`: `0x539030`, `0x52D360`. **No patch.**

### 2.3 `0x010A50F4` / `0x010A5620` — save-file status counters

```
00547D50  D9 86 24 51 0A 01      FLD   [ESI+0x010A5124]        ; status float
00547D56  C7 86 28 51 0A 01 02…  MOV   [ESI+0x010A5128],2     ; mark depleted
00547D60  D8 1D F0 80 5B 00      FCOMP [0x005B80F0]           ; vs 3000.0
00547D6B  7A 09                  JP    0x547D76
00547D6D  FF 05 F4 50 0A 01      INC   [0x010A50F4]           ; one event
00547D76  FF 05 20 56 0A 01      INC   [0x010A5620]           ; one event
```

They are **persistent data**: `0x547460` loads them from a save struct (dword `+0xB4`, byte `+0xBC`,
shorts `+0xB8`/`+0xBA`), `0x5475A0` writes them back, `0x5477B0` resets them, `0x547820` initialises
them once, and `0x547300` uses them in the ratio `0x010A5620 / (0x010A50F4 + 0x010A5620 + active)` over
the 15-entry table at `0x010A5120` (stride `0x40`). The §4 lead is a false positive. **No patch.**

### 2.4 `0x010A5840` — room-302 view controller event counter

`FUN_0054F3B0` state 1 increments once per tick, then branches on `FUN_0054EAF0()` (map-event flags
`0x47`/`0x57`/`0x74`/`0x92`) and compares against the **fps global** every time:

```
54F446  FF 05 40 58 0A 01      INC  [0x010A5840]
54F44C  E8 ?? ?? ?? ??         CALL 0x54EAF0              ; which event
54F456  E8 ?? ?? ?? ??         CALL 0x55AE50              ; EAX = fps
54F45B  39 05 40 58 0A 01      CMP  [0x010A5840],EAX      ; 1 s  → message 0x196
54F477  8D 14 80               LEA  EDX,[EAX+EAX*4]       ; 5·fps → 0x197
54F47A  39 15 40 58 0A 01      CMP  [0x010A5840],EDX
54F49C  8D 04 C0               LEA  EAX,[EAX+EAX*8]       ; 9·fps → close message
54F554/54F571                  `counter < 10·fps` / `< 6·fps` wait gates
```

Every threshold is `k × fps`, so with strategy A (`fps_global = 60`) this is wall-clock correct. In a
tick-only build (`fps_global = 30`) it halves — but so does every other fps-scaled timer, so patching
just this site would be inconsistent. It drives hint messages, not the knock. **No patch.**

## 3. HUD draw code

### 3.1 Two 2D paths

1. **Glyph/icon batcher** — `0x556A40` selects a texture, `0x5570B0`/`0x5571A0` queue a glyph/icon,
   `0x557300`/`0x557360` a rect, `0x559DA0` flushes (→ `0x563D20`, `0x564210`). `0x5570B0`,
   `0x5571A0`, `0x557300` and `0x557360` are called **only** from the rich-text renderer `0x557660`,
   so a non-text HUD element cannot come from here.
2. **Screen-space quads** — struct init `0x5644B0`, atlas rect `0x564830`, screen rect `0x564900`,
   colour `0x5649D0`, then `0x565840` to draw. This is the path used by real HUD elements:
   the film grain (`0x50D8B0` + `0x50D7B0`), the weapon charge gauge (`0x50DF30`/`0x50EC40`,
   `0x50EA60` ring), the .4sh letterbox (`0x4F4870`, top 51 px and bottom 68 px full-width veils), the
   first-person icon (`0x4F4A50`/`0x4F4B50`, below).

### 3.2 The pulsing first-person icon at `0x4F4B50` — candidate for the interaction eye

Reached through the data-table thunk `0x4EF940` (`JMP 0x4F4B50`; its slot is at `0x62BCB0`, in the
same table block as the scene/event handlers `0x4EF760`, `0x4F09E0`, `0x4EF7F0`). Called from the
scene-1 update path, i.e. once per tick — the exact rate is the one thing the F6 probe should
confirm, because the ×2 claim rests on it. It draws one quad from the HUD sheet `0xF004F1DF`, atlas
cell `(0xD0,0)-(0xF8,0x30)`:

| Field | Value | Evidence |
|---|---|---|
| Screen rect | `(117, 74)`, 40×48 (`0x42EA0000`, `0x42940000`, `0x42200000`, `0x42400000`) | `0x4F4C...`: `FUN_00564900(&0x01079A68, DAT_01079AE0, DAT_01079AE4, 0x42200000, 0x42400000)`; the position globals are written only by `0x4F4A50` (init) and never moved |
| Structure | `0x01079A68`, initialised by `0x4F4A50` (`0x5644B0`, `0x564830(0xD0,0,0xF8,0x30)`, `0x564710`, `0x5647F0`) | `0x4F4A50` |
| Counter | `0x01079AF0`, `+1` **per call**: `INC dword ptr [0x01079AF0]` at `0x4F4F99` (`FF 05 F0 9A 07 01`) | disassembly `0x4F4F93` |
| Phase | `FILD [0x01079AF0]; FMUL [0x005BAAA8]; FSIN` at `0x4F4D47`–`0x4F4D5B`; `0x5BAAA8 = 0x3E860A92 = 0.2617994 = π/12`, so the pulse period is **24 calls** | disassembly; `read_memory` |
| Alpha | `(abs(sin)·64 + 96) · 0.6` clamped to 0..255 → `0x01079AF4`; colour `alpha<<24 or 0x808080`; scale `1+abs(sin)·0.2` / `1+abs(sin)·0.1` | `0x4F4D6C`–`0x4F4DB4` |
| Visibility | `0x01079AF7`: set by `0x4F4A50` and `0x4F5070`, cleared by `0x4F4A40` and `0x4F5090` (the interaction-task create/destroy functions `0x4D0530`/`0x4D07E0` call them) | xrefs to `0x01079AF7`, `0x01079AF8` |
| Fade trigger | `0x4F4B40` sets `0x01079AF8`; its **only** caller is `0x500010` (the player-control update, called from `0x500980`), which hides the icon when `FUN_0052EEE0(0)+0x48 != 1` | `0x500073`; decompiled |
| Gate | `if ([0x00FD5A90] != 1) return;` — first-person scene only | `0x4F4B50` head |

So the icon occupies the upper-left of the first-person HUD, is 40×48 px from a HUD sheet, and its
brightness **pulses on a per-call counter with no `1/fps` term** — 24 ticks = 0.80 s at 30 Hz,
0.40 s at 60 Hz. That is exactly the "blinking interaction eye" symptom: same size class, same corner,
and the right kind of bug. The identity as the *eye* is not proven (it could be another HUD glyph from
the same sheet); the test is §5.1.

### 3.3 `0x50BE60` is the message box, and it is `1/fps`-correct

`FUN_0050BE60` (called every frame from `0x4EFBC0`) is the dialogue/message controller
(`0x0108CF60` = mode 0..8, `0x0108CF64` = sub-state). Its blink accumulates `FUN_0055AE60()` = `1/fps`
into `0x0108CF6C` with a 2.0 s wrap and, in sub-states 1/3, calls
`FUN_005573D0(~ROUND(2·t) & 1)`; sub-states 4/5 pulse `FUN_00556B20(ROUND(f·192))`. With
`fps_global = 60` it is already wall-clock correct, so it **cannot** be the owner's 2× eye. The
`FIRST-PERSON.md` §4 note calling it the "eye/cursor HUD flicker" should be read as "message box".

Excluded as well: `0x50ACD0`/`0x50AB20`/`0x50A470` (interaction prompt state machine, markers
`0xFFFFFEFD`…), `0x50C2A0(g,id)`/`0x50C440(g,id)` (message text lookup, e.g. `(4,0xD1)` in the
examine camera), `0x4F4870` (letterbox), `0x50EE30` (full-screen white flash with variable alpha),
`0x50DD60` (charge-gauge segments), `0x4F96F0`/`0x4F93B0` (hole/warp transition effects).

### 3.4 The low-HP bar is still missing

No 2D element found in the first-person HUD path reads a health value. Enumerated and excluded: the
letterbox quads (`0x4F4870`), the film grain (`0x50D8B0`), the charge gauge (`0x50DF30`), the flash
(`0x50EE30`), the warp (`0x4F96F0`), the icon (§3.2). What is left is either a quad drawn from the
player tick (not reached by any of the frame-path callers), a **3D billboard** (the pattern of
`0x545AE0`/`0x5462D0`: transform a world point with `0x421820`, then queue with `0x563D20`), or a
texture with a computed right edge in a function not yet examined. The bottom line is that the
counter list in `FIRST-PERSON.md` §4 does **not** contain it: every counter there is now accounted
for (§2), so the HP bar must be driven by something other than those five globals — most likely a
per-tick read of the player state in a draw function.

### 3.5 The window module: two proven 2× schedules

`0x54F990` (the room-302 window view, the function whose state-≥3 tail is the `0x54FCB1` crash):

```
54FC82  B9 96 00 00 00      MOV  ECX,0x96           ; 150
54FC87  F7 F9               IDIV ECX
54FC8A  C7 05 80 58 0A 01 00 00 00 00   MOV [0x010A5880],0
54FC94  83 C2 5A            ADD  EDX,0x5A           ; threshold = rand%150 + 90 (90..239)
54FC97  66 FF 87 10 04 00 00            INC  word [EDI+0x410]
54FC9E  89 15 84 58 0A 01   MOV  [0x010A5884],EDX
```

state 1 then runs `INC [0x010A5880]; CMP old,[0x010A5884]; JLE tail` (`0x54FAA9`–`0x54FABC`).
At 30 Hz the wait is 3.0–8.0 s; at 60 Hz 1.5–4.0 s. `0x010A5880`/`0x010A5884` have **no other users**
(xrefs: `0x54F990` only).

`0x54F770` (`[0x010A5860]`) advances a phase by `(tick delta) × 0.0001` per state-1 tick
(`0x54F8FE FMUL [0x005B79C0]`, `0x54F90C FADD [0x010A5904]`) and samples `sin(π·phase)` and
`sin(5π·phase)`; it is 2× at 60 Hz as well. `0x5B79C0` is the shared `0.0001f` (19 readers) — patch
the operand, never the constant.

Excluded for the knock: `0x4D3E40` is a generic **delayed-sound task** (`INC [task]` per tick,
`CMP [task],<delay>`, then SE `task[1]`), registered in the table at `0x61AD44`; no room-302 caller
was traced to it. `0x54BAE0` shows first-person look is fps-normalised (`0.6/fps`, `1.5/fps`), and
`0x4D6C70` schedules haunts with `rand % (fps·60·k)` — both already correct at 60 Hz.

## 4. Candidate patches

`.text` file offset = VA − 0x400E00, `.rdata` = VA − 0x401A00. Signatures are masked-regex, checked
against the installed exe; hit counts are whole-file.

### 4.1 `window-wait-double` — window-view wait threshold ×2 (cleanest, verified)

| Field | Value |
|---|---|
| Site | `0x54FC8A` (RVA `0x14FC8A`, file `0x14EE8A`), 26 bytes, covers `0x54FC8A`–`0x54FCA3` |
| Original | `C7 05 80 58 0A 01 00 00 00 00 83 C2 5A 66 FF 87 10 04 00 00 89 15 84 58 0A 01` |
| Patched | `31 C0 A3 80 58 0A 01 83 C2 5A 03 D2 66 FF 87 10 04 00 00 89 15 84 58 0A 01 90` |
| Effect | reset the counter with `XOR EAX,EAX; MOV [0x010A5880],EAX` (frees 3 bytes), then `ADD EDX,0x5A; ADD EDX,EDX` → threshold `= 2·(rand%150+90)` = 180..478 ticks = 3.0–8.0 s at 60 Hz, i.e. the stock wall-clock wait. `EAX` holds the `IDIV` quotient and is dead; flags are not live; the `INC word [EDI+0x410]` is preserved and only shifts one byte (it is not a branch target, and the 26-byte block ends exactly at the `CALL 0x55C650` at `0x54FCA4`) |
| Masked signature | `C7 05 80 58 0A 01 00 00 00 00 83 C2 5A 66 FF 87 10 04 00 00 89 15 84 58 0A 01` (1 hit, off 0) |
| Gate | only at a 60 Hz tick; at 30 Hz it would double the wait to 6–16 s, so gate it with the tick knob |

### 4.2 `eye-pulse-operand` — icon pulse period ×2 ("halve the increment")

| Field | Value |
|---|---|
| Site | operand of `FMUL float ptr [0x005BAAA8]` at `0x4F4D4D`; the address bytes are at `0x4F4D4F` (RVA `0xF4D4F`, file `0xF3F4F`) |
| Original | `A8 AA 5B 00` (`0x005BAAA8`, the shared `π/12`) |
| Patched | address of a DLL-owned `π/24` float (`92 0A 06 3E` = `0.1308997f`) |
| Effect | `sin(counter·π/24)` → period 48 calls = 0.8 s at 60 Hz, matching stock |
| Masked signature | `DB 05 ?? ?? ?? ?? D8 0D ?? ?? ?? ?? D9 5C 24 18 D9 44 24 18 D9 FE` (1 hit, file `0xF3F47`) |
| Why not the constant | `0x5BAAA8` has 19 readers (`0x50E0F0`, `0x497AF0`, `0x49E050`, `0x4A10A0`, `0x4C8030`, …) |
| Caveat | the operand patch needs a DLL-authored float; the static alternative — advancing `0x01079AF0` every other call — has no room at `0x4F4F99` (`INC` is 6 bytes, the block ends at `0x4F4F9F`) |

### 4.3 `view-phase-operand` — second view phase ×0.5

| Field | Value |
|---|---|
| Site | operand at `0x54F900` (inside `D8 0D C0 79 5B 00` at `0x54F8FE`; RVA `0x14F8FE`, file `0x14EAFE`, operand bytes `0x14EB00`) |
| Original | `C0 79 5B 00` (`0x005B79C0`, shared `0.0001f`, 19 readers) |
| Patched | address of a DLL-owned `0.00005f` (`17 B7 51 38`) |
| Masked signature | `D8 0D ?? ?? ?? ?? 66 FF 86 10 04 00 00 57 D8 05 ?? ?? ?? ??` (1 hit, file `0x14EAFE`) |
| Gate | only while `[0x010A5860]` view is active; confirm at runtime that `0x010A5904` is not reused |

### 4.4 Do not patch statically

* `0x010A1E2C` (§2.1): immediates shared with the clip select and `player+0x240`; use the DLL
  half-rate freeze.
* `0x010A5020` (§2.2): a tick stamp, no threshold.
* `0x010A50F4`/`0x010A5620` (§2.3): save data.
* `0x010A5840` (§2.4): already `k × fps`.

## 5. Not proven / next probes

1. **Is `0x4F4B50` the interaction eye?** Runtime check: log `0x01079AF7` (shown) and `0x01079AF8`
   (fade trigger) while standing in front of and away from an interactable in Room 302, and once while
   walking; if the icon blinks only with an object in range (or only while standing still, which the
   `0x500010` call implies), the identity is settled. `[0x00FD5A90]` must be 1 in Room 302 — that
   also pins the scene numbering.
2. **The low-HP bar** (§3.4) — the §4 counter list is now fully explained, so it is driven by a
   per-tick value, not a global counter. Best remaining probe: breakpoint `0x564900` (screen rect) in
   gameplay and log the four arguments while HP is low; the caller identifies the bar.
3. **The window-knock rate** — most likely `0x010A5880`/`0x010A5884` (§3.5, proven 2×) or a per-tick
   animation inside the knock's own callback. Watch `0x010A5880` and `0x010A5884` on a window
   interaction: one write of 90..239, then `+1`/tick. `0x4D3E40` is the generic delayed-sound task but
   its room-302 caller was not traced.
4. **A clean `0x010A1E2C` fix** depends on a runtime check that nothing reads the counter between the
   `INC` at `0x53CB6F` and the end of the tick; the freeze must run late.
5. The two room-302 view modes (`0x54F990` with `[0x010A5900]`, 5 %; `0x54F770` with `[0x010A5860]`,
   20 %) are named "window look" and "other view" after `FIRST-PERSON.md`; which one the owner calls
   the window is not proven. `0x54F990` is the one with the `0x54FCB1` crash tail.

---

## 6. Runtime results (owner runs, DLL 0.9.12/0.9.13)

* The pulsing icon `0x4F4B50` **is** the interaction eye: `[tick] eye` made it equal at 30/60 Hz
  (owner). Its counter `0x01079AF0` advances once per tick (F6: 300 writes / 5 s at 60 Hz, 150 at 30).
* The window knock follows the clicks: SE `0xC618` from `0x54C5E3` <- `0x5001F8` at about the same
  rate at 30 and 60 Hz. No fix.
* The HP bar is `FUN_0050E660` (5 px at (41, 44), width `FUN_00551BF0() * 134`), found with the F6
  call watch on `0x564900`; its blink is `FUN_0050E0F0` (three per-tick sine branches). Fixed by
  `[tick] hp_bar` in 0.9.13. Evidence: `docs/validation/09-ui-ticks-2026-11-29.md`.
