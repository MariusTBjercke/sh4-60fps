# Skip-intro (dev-only) — reverse-engineering findings

Read-only pass over `SILENT HILL 4.exe` (GOG, file version 1.0.0.1, 2 793 472 bytes,
sha256 `1f846769ebc68f953bbe29936f9475b6f9facdef19abdeb404cf71c358f26833`), 2026-11-29.
Every byte quoted below was read from the file (section table + raw offsets), not from the
decompiler; `python tools\verify-sites.py` is unaffected because nothing in this pass changed
`data/sites.json`. Nothing here is committed.

**Goal:** a dev-only patch that takes the game from launch straight to the title screen's
"New Game / Load" menu, without the logo slideshow, without the intro movie and without the
attract loop.

**Bottom line.** The boot path is
`state 0 (2 ticks) → state 1 (3 logo screens, ~10 s) → state 2 (movie m_00.pac, 142.5 s) → state 3 (title/menu)`.
One immediate byte at `0x42CCF1` turns the `state 0 → state 1` transition into `state 0 → state 3`;
the title screen then runs its own loader, font/menu init and save-exists check. One more byte at
`0x52A8AB` keeps the menu from starting the attract movie after 60 s idle. See candidates A and E.

---

## 1. How the boot flow actually works

### 1.1 The state stack

The dispatcher `FUN_0042D1A0` (`0x42D1A0`) does, every tick:

```
EAX = FUN_00555C40()                  ; 0x555C40: return stack[depth]
call [EAX*4 + 0x611964]               ; 8-entry handler table
[0x013DC324] += 1                     ; frame counter
FUN_00553850(0)                       ; entity update pass
```

The "current game state" is not one dword: it is a **stack of small integers**, indexed by a
depth counter.

| Address | Kind | What | Evidence |
|---|---|---|---|
| `0x01236D48` | dword (BSS) | Stack depth (0 at boot) | `0x555C20 INC`, `0x555C30 DEC`, reader `0x555C40` |
| `0x01236D4C` | 16 dwords (BSS) | The value stack; `stack[0]` is the top-level game state | `0x555C40 MOV EAX,[ECX*4+0x1236D4C]`; `0x555C50`/`0x555C80` clear deeper entries |
| `0x555C40` | function | `return stack[depth]` | one-liner |
| `0x555C20` | function | `depth++` | `INC dword ptr [0x01236D48]` |
| `0x555C30` | function | `depth--` | `DEC` |
| `0x555C10(i, v)` | function | `stack[i] = v` (raw write) | `MOV [ECX*4+0x1236D4C], EAX` |
| `0x555C50(v)` | function | `stack[depth] = v`, then zero the deeper entries | decompiled loop |
| `0x555C80()` | function | `stack[depth]++`, then zero the deeper entries | decompiled loop |
| `0x555BF0` | function | zero 16 dwords from `0x01236D48` | decompiled |
| `0x555CB0` | function | copy 16 dwords from the saved stack at `0x013D67A0` | decompiled |
| `0x611964` | pointer table, 8 entries | `0x42CCD0, 0x42CD40, 0x42CDE0, 0x42CE40, 0x42CF10, 0x42CFF0, 0x42D0E0, 0x42D180` | `read_memory 0x611964` |
| `0x013DC324` | dword (BSS) | Frame counter, zeroed by state 0 | xrefs `0x42CCD0`, `0x42D1AC` |

Each handler calls `FUN_00555C20` on entry and reads `stack[depth]` again — that value is its
**sub-state**. Handlers pop with `FUN_00555C30` before returning; a handler that wants to change
the top-level game state pops first and then calls `FUN_00555C50(newState)` while depth is 0.

At boot the whole stack is zero (BSS), so the first tick dispatches state 0.

### 1.2 The eight handlers and the boot path

| State | Handler | What it does | Evidence |
|---|---|---|---|
| 0 | `0x42CCD0` | Tick 1: `0x13DC324 = 0`, `0x00F9D900 = 0`, sub 0→1. Tick 2: pop; `if (0x00FD5A64 == 0) { stack[0] = 1; 0xFD5A64 = 1; } else { stack[0] = 3; 0x527A50(0); }` | disassembly `0x42CCD0`–`0x42CD30` |
| 1 | `0x42CD40` | Sub 0: allocate a 0-byte entity slot into `0x00F9D900`, sub→1, fall into sub 1. Sub 1: `0x519160` (logo machine). Sub 2: sub→3. Sub 3: free slot; pop; `if (0x013D1970 == 0) stack[0] = 2; else { stack[0] = 3; 0x527A50(1); }` | disassembly `0x42CD40`–`0x42CDC0`; jump table `0x42CDC4` = `0x42CD56 / 0x42CD6A / 0x42CD74 / 0x42CD7E` |
| 2 | `0x42CDE0` | Sub 0: allocate slot, sub→1. Sub 1: `0x5211B0` = play movie **0** (blocking) then sub→2. Sub 2: free slot; pop; `stack[0] = 3; 0x527A50(2)` | disassembly `0x42CDE0`; `0x5211B0` = `PUSH 0; CALL 0x412EF0; ADD ESP,4; JMP 0x555C80` |
| 3 | `0x42CE40` | Loader + **title/menu screen**: sub 0 init (`0x4052E0`, slot, `0x4141A0`, `0x56D770(0)`, `0x55A200`, `0x402590(1)`); sub 1 polls `0x56D7A0`; sub 2 runs `0x52A760` (menu) until it returns a target state into `0x00F9D8F8`; sub 3 frees, pops, `stack[0] = 0x00F9D8F8` | disassembly `0x42CE40`–`0x42CF0D` |
| 4 | `0x42CF10` | Save/load slot screen: `0x571B40` (slot list, save preview, load); can set `0x013D1970 = 1` and `stack[0] = 6` | disassembly `0x42CF10`; `0x571B40` case `0x67`/`0x3e6` |
| 5 | `0x42CFF0` | Extras screen (`0x51E690` zeroes `0x01090840`, asset loads `0xF000F1E8/F1E9`, `0x526BE0`, `0x4F81B0`) | disassembly `0x42CFF0` |
| 6 | `0x42D0E0` | Gameplay; sub 2 calls the event phase machine `0x4EFB80` every tick | disassembly; `docs/re/BINARY-MAP.md` |
| 7 | `0x42D180` | `PostMessageA(hwnd, WM_CLOSE, 1, 1)` | one-liner |

`FUN_00527A50(byte)` (`0x527A50`) stores one byte at `0x0065519C` — the loader's "destination"
byte. Its only reader is `0x52A728` inside `FUN_0052A670`: `DAT_01093AD8 = (3 < byte < 6)`. Its
**initial file value is `1`** (`0x65519C` = `01 00 00 00` in the image), which is exactly what the
normal state-1 exit writes, so a boot path that never calls `0x527A50(1)` still leaves the same
value.

`0x00FD5A64` is read and written **only** by state 0 (xrefs: `0x42CCE7`, `0x42CCFA`), i.e. it is a
one-shot guard inside the boot handler, not a movie/logo flag.

The complete boot tick chain, as written:

| From | Condition | Writes | To |
|---|---|---|---|
| boot | — | stack all zero | state 0 |
| state 0, tick 1 | `stack[1] == 0` | `0x13DC324 = 0`, `0x00F9D900 = 0`, `stack[1] = 1` | state 0 |
| state 0, tick 2 | `0x00FD5A64 == 0` | `stack[0] = 1`, `0x00FD5A64 = 1` | state 1 |
| state 0, tick 2 (else) | `0x00FD5A64 != 0` | `stack[0] = 3`, `0x0065519C = 0` | state 3 |
| state 1 sub 0 | — | `0x00F9D900 = 0x552000(0)`, `stack[1] = 1` | state 1 sub 1 |
| state 1 sub 1 | logo machine | `stack[2]`, `0x0108FA90` | state 1 sub 1 |
| state 1 sub 1 end | `stack[2]` becomes 3 | `stack[1] = 2` | state 1 sub 2 |
| state 1 sub 2 | — | `stack[1] = 3` | state 1 sub 3 |
| state 1 sub 3 | `0x013D1970 == 0` | free slot, `stack[0] = 2`, `0x0065519C = 2` | **state 2 (movie)** |
| state 1 sub 3 | `0x013D1970 != 0` | free slot, `stack[0] = 3`, `0x0065519C = 1` | state 3 |
| state 2 sub 1 | every tick | movie 0 playback (blocks), `stack[1] = 2` | state 2 sub 1 |
| state 2 sub 2 | — | free slot, `stack[0] = 3`, `0x0065519C = 2` | state 3 |
| state 3 sub 2 | `0x52A760() != 0` | `0x00F9D8F8 = target`, `stack[1] = 3` | state 3 sub 3 |
| state 3 sub 3 | — | free slot, `stack[0] = 0x00F9D8F8` | target state |
| title, idle 60 s | `0x010928A4 < 1` | `0x00655280 = 2` | (returned) → state 2 |
| gameplay → title | loop `0x0107BF60 == 3` | zero stack, `stack[0] = 3` | state 3 |

`0x013D1970` (getter `0x56F130`, setter `0x56F140`) is the game's own "a save was loaded, do not
replay the intro movie" flag. It is BSS (0 at boot) and is set to 1 only from the save/load paths
(`0x570B90` case 3, `0x571B40` case `0x67`). So on a cold boot state 1 always takes the movie
branch.

### 1.3 The logo sequence (state 1, ~300 ticks = 10 s at 30 fps)

`FUN_00519160` (`0x519160`) dispatches a second-level sub-state through the table
`0x654170` = `0x518900, 0x518950, 0x518E30, 0` (entries are code pointers, not xrefs; read from
`0x654170`):

| Sub | Function | What |
|---|---|---|
| 0 | `0x518900` | waits until the logo asset `0xF000F1E3` is loaded: `0x573470` allocates a slot (`0x552000`) and loads the asset through the runtime asset table at `0x13D25F8` into `0x5690E0`; when it returns 0 the sub-state advances |
| 1 | `0x518950` | creates the two full-screen sprite objects at `0x0108FA18` / `0x0108F9A0` from the same atlas (512×448 at 0,0), returns 1 → advances |
| 2 | `0x518E30` | the slideshow: per screen `DAT_0108FA90 = 0,1,2`; fade out 128→0 at `128/fps` per tick (= 30 ticks), hold black `2*fps*fps*0.033333335` (= 60 ticks), fade in at `3 × 128/fps` (= 10 ticks); screen draw callbacks `0x518AA0 / 0x518BE0 / 0x518D20` from the table at `0x654164`; after the third fade-in it calls `0x5230D0`/`0x5212E0` (RGB ramp from the colour) and returns 1 |

The three screens are sprite-sheet cuts 0 / 2 / 3 of local asset `0xF000F1E3` (the callbacks call
`0x5645B0/0x5645D0(0xF000F1E3, cut)`); screen 2 also draws text id `0xC5` via `0x50B5B0`.
**The exact images are not named by code** — a screenshot would be needed. There is **no input
check anywhere in this machine**: the logos cannot be skipped by pressing a button.

After the third cycle, `0x519160` sees `stack[2] == 3` and increments `stack[1]` (state 1's
sub-state) to 2; state 1 then walks 2 → 3 → exit on the next two ticks.

### 1.4 The intro / attract movie (state 2) and the movie player

`0x5211B0` is the whole of state 2's sub 1:

```
PUSH 0
CALL 0x5211A0        ; JMP 0x00412EF0
ADD ESP,4
JMP 0x555C80         ; stack[1]++ (1 -> 2)
```

so state 2 always plays **movie index 0**. The movie player is shared with in-game cutscenes
(call sites of the `0x5211A0` thunk: `0x5211B2` = movie 0, `0x4CD4BC` = dynamic index from event
data, `0x4D299D` = 1, `0x4E4ABA` = 2..5, `0x4E4AC4` = 6).

| Address | What | Evidence |
|---|---|---|
| `0x412EF0` | `play_movie(index)`: `0x412A50(index)`, then a `PeekMessage` loop rendering frames until the movie ends or the skip fade finishes; then the stop path `0x4130A0`, `0x413B10` (release the graph), `0x50AE00`, `0x5212E0(colour)` (RGB gamma ramp). The start side calls `0x406BF0(1)` from `0x412A50` | disassembly `0x412EF0`, `0x412A50` |
| `0x412A50` | clamp index 0..0xD; path = `0x572BD0()` + name from table `0x60FF78 + index*0x104`; build the DirectShow graph through `dshow.dll` (the "ole32-like" import: `CoCreateInstance` etc.) via `0x413880`; set `0xECB1B4=1`, `0xECB1A8=index`, `0xECB1A0=0`, `0xECB1B0=(30/fps)/36`, `0xECB1A4=clear colour` | disassembly `0x412A50` |
| `0x412CA0` | per-frame: get time, poll input; if `time + 1.2 > duration` **or** a skip input is held → `0xECB198 = 1` (fade out); render the current frame with alpha `0xECB1A0`; present | disassembly `0x412CA0` |
| `0x413110` | `movie_ended()` (status == 1) | `0x4130B0` wrapper |
| `0x60FF78` | 14 × `0x104` records: `name[0x100]` + float duration at `+0x100`; entry 0 = `m_00.pac`, duration `0x430E8000` = 142.5 s | file bytes at `0x60FF78` and `0x610078` |
| `0x572BD0` | movie directory: registry `HKLM\SOFTWARE\Konami\SILENT HILL 4\1.00.000\Movie Install` (`0x413D20`), else a CD volume named `SH4`, else `.\movie\` | decompiled |

Movie-player globals:

| Address | Meaning |
|---|---|
| `0x01091AEC` | movie/clear colour returned by `0x5230D0` |
| `0x00ECB1A8` | current movie index |
| `0x00ECB1AC` | DirectShow graph / player object |
| `0x00ECB1B4` | "movie playing" flag (`0x412EF0` loops while 1) |
| `0x00ECB198` | "fade-out / skip" flag |
| `0x00ECB1A0` | current alpha 0..1 |
| `0x00ECB1B0` | alpha step = `(30/fps)/36` → 36 frames = 1.2 s at 30 fps |
| `0x00ECB1A4` | clear colour used after the movie |

### 1.5 The title screen / main menu (state 3)

`FUN_0052A760` (`0x52A760`) is the menu state machine, called from state 3 sub 2:

| Sub | What | Evidence |
|---|---|---|
| 0 | load asset `0xF000F1E4`, sub→1 | `0x52A7C2` |
| 1 | wait for the async loader (`0x569520(1)`), `0x52A670` (title init: `0x527C80`/`0x527D50` panels, `0x529820` 256×4 menu slots), set fade 128 and **idle timer `0x010928A4 = fps*0x3C` = 60 s**, sub→2 | `0x52A7ED`–`0x52A813` |
| 2 | fade 128→0 at 2.0/tick (6.0/tick if confirm is held) → sub→3, sets `0x01093AE6 = 1`, `0x00655284 = -1` | `0x52A81D`–`0x52A89D` |
| 3 | idle timer counts down; `0x528A50` reads the menu; when `0x010928A4 < 1` → `0x00655280 = 2` (attract movie) and sub→… | `0x52A8A2`–`0x52A954` |
| 100 | when the fade value reaches 128: set `0x00FD5A74`/`0x00FD5A78` from the selected item, sub→101 | `0x52AA17`–`0x52AA91` |
| 101 | `0x529C10`, `0x5521E0`, `0x528950`; return `0x00655280` (the target state) | `0x52AAAE`–`0x52AB1C` |

The menu table is at `0x655138`, five `0x10`-byte records terminated by a zero text id:

| # | text id | target state | flag (+0xC) |
|---|---|---|---|
| 0 | `0xC6` (198) | 6 | 0 (New Game) |
| 1 | `0xC7` (199) | 6 | 1 (load/continue) |
| 2 | `0xC8` (200) | 4 | 0 (save/load screen) |
| 3 | `0xC9` (201) | 5 | 0 (extras) |
| 4 | `0x30` (48) | 7 | 0 (quit) |

`0x528A50` is the input handler: up/down (`0x405530`/`0x405550`), confirm (`0x405490`), cancel
(`0x4054B0`), horizontal stick, sound ids `0x9C40`/`0x9C42`/`0x9C47`, the special "New Game"
confirmation for `state == 6 && flag == 0`, and the save-exists check `0x56F530` for the load item.
The title screen's own init and save check therefore all live in state 3 / `0x52A760`; nothing in
state 2 prepares them.

**Attract loop:** if nothing is pressed for 60 s, state 3 returns target `2`; the loader switches to
state 2, plays `m_00.pac`, and state 2 then returns to state 3. So the attract "loop" is
`state 3 ⇄ state 2` with a 60 s timer, and the attract movie is the same `m_00.pac` as the intro.

**Return to title from gameplay** is the main loop's fade state machine: at `0x415163`, when
`0x0107BF60 == 3`, the loop runs `0x414A00`, `0x555BF0` (zero the state stack), `0x555C10(0, 3)`,
`0x517550`, the subsystem resets, and `0x00FD5C20 = 0`. That is the code that confirms state 3 is
the title screen.

### 1.6 Correction: what `0x517240` / `0x515910` / `0x515A10` / `0x515C40` are

The briefing called this cluster the intro-movie player. It is the **pause/item-menu overlay**:

* `0x515A10` walks 10 list entries (stride `0xB0`, `this+0x58`) and draws them with a sine
  highlight; `0x515C40` fades individual entries (8-frame budget `fps*0.033333335*8`);
  `0x515910` is an input/idle handler (timeout `fps*5`, confirm/cancel checks).
* `0x517240`, `0x514AD0` set `_0108ECA4 = fps*5 + 1 + fps` and `0x0108ECA8 = 3` — a 5 s UI
  timeout for that overlay, not a movie timeout. `0x517240` is reached from `0x41517B` (the
  reset-to-title batch) and `0x4F5090`.
* The movie player (`0x412EF0`) contains **no** 5 s timeout. Its timing is the per-movie duration
  (`m_00` = 142.5 s) and the 1.2 s fade (`(30/fps)/36` per frame).

### 1.7 Global summary

| Address | Hold what | Written by | Read by |
|---|---|---|---|
| `0x01236D48` | state-stack depth | `0x555C20/30` | `0x555C40` |
| `0x01236D4C` | state stack (16 dwords) | `0x555C10/50/80`, `0x555BF0`, `0x555CB0` | `0x555C40` |
| `0x013DC324` | frame counter | `0x42D1AC`, `0x42CD17` (state 0) | `0x53C250`, `0x545160` |
| `0x00FD5A64` | state-0 one-shot guard | state 0 only | state 0 only |
| `0x013D1970` | "save loaded, skip intro movie" | `0x56F140` (save/load paths) | `0x56F130` → state 1 exit |
| `0x0065519C` | loader destination byte (initial 1) | `0x527A50` | `0x52A728` |
| `0x0108FA90` | logo screen index 0..2 | `0x518E30` | `0x518E30`, `0x654164` |
| `0x0108F990` / `0x0108F994` | logo fade value / step | `0x518E30` | `0x518E30` |
| `0x010928A4` | title idle timer (fps×60) | `0x52A760` | `0x52A760` |
| `0x0109289C` / `0x010928A0` | title fade value / step | `0x52A760` | `0x52A760` |
| `0x00655280` | next game state returned by the menu (initial `0xFFFFFFFF`) | `0x52A760` | `0x52A760`, state 3 |
| `0x00655284` | selected menu item (initial `0xFFFFFFFF`) | `0x52A760`, `0x528A50` | `0x52A760` |
| `0x00ECB198` / `0x00ECB1A0` | movie skip flag / alpha | `0x412A50`, `0x412CA0` | `0x412EF0`, `0x412CA0` |
| `0x00ECB1B4` / `0x00ECB1A8` | movie playing / index | `0x412A50`, `0x412EF0` | `0x412EF0` |
| `0x00ECB1B0` | movie fade step `(30/fps)/36` | `0x412A50` | `0x412CA0` |

---

## 2. Candidates

All six rows were verified against the file (section, file offset, original bytes, masked
signature uniqueness) with `local\verify_skip_intro.py`; output at the end of this section.
The image is fixed-base, so VA = RVA + `0x400000`. "Proven" means read from code; none of these
has been run in the game yet.

### A. `skip-boot-to-menu` — recommended, 1 byte

| | |
|---|---|
| VA | `0x42CCF1` (RVA `0x2CCF1`, `.text`, file offset `0x2BEF1`) |
| Original | `01` (the immediate of `PUSH 0x1` at `0x42CCF0`, consumed by `CALL 0x555C50`) |
| Patched | `03` |
| Signature | `A1 64 5A FD 00 85 C0 75 15 6A ?? E8 ?? ?? ?? ?? 83 C4 04 C7 05 64 5A FD 00 01 00 00 00 C3` |
| Signature VA / offset | `0x42CCE7` / site at +10 |
| Unique | yes (1 hit in the file) |

What it does: on state 0's second tick, `0x555C50(3)` is called instead of `0x555C50(1)`, so
`stack[0] = 3` and the next dispatch is the title-screen loader. Logos (state 1) and intro movie
(state 2) never run. `0x00FD5A64` is still set to 1 (harmless, state 0 never runs again) and
`0x0065519C` keeps its initial value 1, exactly what the normal logos path writes.

Proven by code: the state flow above. Needs a runtime test: that the title screen's loader/menu
work when entered from state 0 (see §4).

### B. `skip-intro-movie` — 2 bytes

| | |
|---|---|
| VA | `0x42CDA2` (RVA `0x2CDA2`, `.text`, file `0x2BFA2`) |
| Original | `74 12` (`JZ 0x42CDB6`, the `0x013D1970 == 0` branch to state 2) |
| Patched | `90 90` |
| Signature | `E8 ?? ?? ?? ?? E8 ?? ?? ?? ?? 85 C0 ?? ?? 6A 03 E8 ?? ?? ?? ?? 6A 01 E8 ?? ?? ?? ?? 83 C4 08 C3` |
| Signature VA / offset | `0x42CD96` / site at +12 |
| Unique | yes |

What it does: the state-1 exit always takes the `state 3` branch. The three logo screens still
play (~10 s), the intro movie is skipped. This is the "conditional jump to flip" candidate.

Proven by code: the branch semantics. Needs a runtime test: none beyond the usual.

### C. `skip-logos` — 4 bytes (jump-table entry)

| | |
|---|---|
| VA | `0x42CDC4` (RVA `0x2CDC4`, `.text`, file `0x2BFC4`) |
| Original | `56 CD 42 00` (`0x0042CD56`, state-1 sub-state 0 = slot alloc + `0x519160`) |
| Patched | `7E CD 42 00` (`0x0042CD7E`, the exit block) |
| Signature | `83 C4 04 C3 8D 49 00 ?? ?? ?? ?? 6A CD 42 00 74 CD 42 00 7E CD 42 00` |
| Signature VA / offset | `0x42CDBD` / site at +7 |
| Unique | yes |

What it does: the first tick in state 1 jumps straight to the exit block (`0x42CD7E`): the
zero-length slot free is a no-op, the handler pops, and state 1 resolves to state 2 or 3 on the
same tick. The logo asset is never loaded or drawn; the intro movie still plays (unless B or D is
also applied).

Proven by code: table + exit block. Needs a runtime test: none beyond the usual (nothing was
drawn before the normal path's first tick either).

### D. `skip-movie-player-call` — 5 bytes

| | |
|---|---|
| VA | `0x5211B2` (RVA `0x1201B2`, `.text`, file `0x1203B2`) |
| Original | `E8 E9 FF FF FF` (`CALL 0x5211A0`, the thunk to `0x412EF0`) |
| Patched | `90 90 90 90 90` |
| Signature | `6A 00 ?? ?? ?? ?? ?? 83 C4 04 E9 C1 4A 03 00` |
| Signature VA / offset | `0x5211B0` / site at +2 |
| Unique | yes |

What it does: state 2's per-tick call to the movie player becomes nothing; the `PUSH 0` is still
balanced by the following `ADD ESP,4`, `0x555C80` still advances the sub-state, and state 2 walks
0 → 1 → 2 → 3 in two ticks without ever loading a movie. This also disables the **attract** movie
(the title's idle timeout still returns state 2, but the movie is not played). It does **not**
touch the in-game cutscene call sites (`0x4CD4BC`, `0x4D299D`, `0x4E4ABA`, `0x4E4AC4`) because
they call the thunk, not this site.

Proven by code: the call site and its stack balance. Needs a runtime test: whether the two extra
state-2 ticks cause a visible flash (it should not; state 2 draws nothing without the player).

### E. `title-no-idle-attract` — 1 byte

| | |
|---|---|
| VA | `0x52A8AB` (RVA `0x12A8AB`, `.text`, file `0x129AAB`) |
| Original | `48` (`DEC EAX` — the idle timer decrement) |
| Patched | `90` |
| Signature | `A1 A4 28 09 01 3B C3 74 06 ?? A3 A4 28 09 01` |
| Signature VA / offset | `0x52A8A2` / site at +9 |
| Unique | yes |

What it does: `0x010928A4` (the idle timer) is still re-armed on input, but it never counts down,
so `if (0x010928A4 < 1)` in case 3 never fires and `0x00655280` is never set to 2 by the timer.
The title screen stays on the menu indefinitely. `0x010928A4` has no other reader or writer
(xrefs: `0x52A760` only), so the patch is local to the menu.

Proven by code. Needs a runtime test: idle 90 s and confirm no movie.

### F. `movie0-duration-zero` — 4 bytes (data, not code)

| | |
|---|---|
| VA | `0x610078` (RVA `0x210078`, `.data`, file `0x20DA78`) |
| Original | `00 80 0E 43` (`142.5f` — the `m_00.pac` duration) |
| Patched | `00 00 00 00` |
| Signature | `?? ?? ?? ?? 6D 5F 30 31 2E 70 61 63` (`m_00.pac`'s record, followed by `m_01.pac`) |
| Signature VA / offset | `0x610078` / site at +0 |
| Unique | yes |

What it does: `0x412CA0`'s first check `time + 1.2 > duration` is true immediately, so the player
sets `0x00ECB198 = 1` (its own skip path) on the first frame. With alpha still 0, `0x412EF0` then
exits on the next check, so the movie runs for one frame and tears the graph down normally.
It affects **only** movie 0 (intro and attract); in-game cutscenes use 1..6, but a movie-gallery
replay of `m_00` would also be skipped.

Proven by code: the duration check and exit condition. Needs a runtime test: audible blip / one
black frame, and the gallery behaviour.

### Verification

```
python local\verify_skip_intro.py
  skip-boot-to-menu        VA 0042ccf1  orig 01            -> 03            sig 1 hit @ 0x2bee7
  skip-intro-movie         VA 0042cda2  orig 74 12         -> 90 90         sig 1 hit @ 0x2bf96
  skip-logos               VA 0042cdc4  orig 56 CD 42 00   -> 7E CD 42 00   sig 1 hit @ 0x2bfbd
  skip-movie-player-call   VA 005211b2  orig E8 E9 FF FF FF -> 90 90 90 90 90  sig 1 hit @ 0x1203b0
  title-no-idle-attract    VA 0052a8ab  orig 48            -> 90            sig 1 hit @ 0x129aa2
  movie0-duration-zero     VA 00610078  orig 00 80 0E 43   -> 00 00 00 00   sig 1 hit @ 0x20da78
RESULT: OK
```

### Recommended combinations

| Intent | Sites |
|---|---|
| Dev skip-intro: launch → title menu, no logos, no movie, stays on the menu | **A + E** (2 bytes) |
| Skip only the intro movie (keep logos) | B |
| Skip only the logos (keep the intro movie) | C |
| Kill every movie (intro, attract and the state-2 flicker) without changing the state flow | D |
| Data-only version of "no intro movie", keeps the player's own teardown | F |

A alone already reaches the menu; E only matters if the run can sit idle for 60 s. B and C are
mutually independent and compose with A (A makes them moot). D and F must not be combined with
each other.

---

## 3. Does Start/Enter already skip a movie?

**Yes, in the movie player, but only after the fade-in has finished.** The code path is
`0x412CA0` (per frame):

```
0x412D15  CALL FUN_00405490        ; menu confirm action (0x5FF28C)
0x412D1E  CALL FUN_004054B0        ; menu cancel action (0x5FF290)
0x412D27  PUSH 0xD; PUSH 0; CALL FUN_004F8440   ; pad button mask
0x412D36  CALL FUN_00521140        ; controller SkipDemo check (always 1: 0x013D68A8 is BSS 0)
0x412D3F  FLD alpha; 0x412D45 FCOMP 0.9f (0x5B7520)
0x412D52  MOV [0x00ECB198], 1      ; start fade-out (the skip)
```

* Any of confirm / cancel / pad mask `0xD` arms the path; `FUN_00521140` (`0x521140`) then checks
  `0x013D68A8`, which has no writer in this build and is BSS (0 at boot), so the `switch` falls
  through to `return 1`. In practice the first three inputs are the skip.
  `FUN_00405490`/`FUN_004054B0` read the menu confirm/cancel action flags at `0x005FF28C` /
  `0x005FF290`; `input.ini` maps `KB_Enter=0x1C` and `KB_Cancel=0x01`, though the exact
  action↔key binding was not traced.
* The skip is gated on `alpha > 0.9`, i.e. after ~33 of the 36 fade-in frames (`~1.1 s`); during
  the first second of the movie, input is ignored.
* The skip sets `0x00ECB198 = 1`; `0x412CA0` then decreases `0x00ECB1A0` by `(30/fps)/36` per
  frame and `0x412EF0` returns when `alpha < 0.01` — a ~1.2 s fade-out, then the normal teardown
  (`0x4130A0` release, `0x413B10` graph release, `0x50AE00`, `0x5212E0` clear). This is the safest
  path to force, because it is exactly the path the game itself uses.
* The same skip applies to the attract movie and to in-game cutscene movies (`0x4CD480` etc. call
  the same `0x412EF0`).
* **The logo screens (state 1) have no input check at all** — `0x518900`, `0x518950` and
  `0x518E30` never poll input. Only movie playback is skippable.
* The game's own "do not replay the intro" flag is `0x013D1970`: when a save has been loaded, the
  state-1 exit goes straight to the title (the `else` branch at `0x42CDA4`). A cold boot starts
  with 0, so the movie always plays.

To force the skip path there is no single byte: the two `MOV [0x00ECB198],1` writes are
`0x412D09` (time-based end) and `0x412D52` (input skip). Candidate F is the practical data-level
way to trigger `0x412D09` on the first frame; candidate D bypasses the player entirely.

---

## 4. Risks and what still needs the running game

Code-level risks (all need the owner's test to confirm or dismiss):

1. **State 3 entered from state 0 is a new path.** Stock reaches state 3 either from state 2
   (movie) or from state 1 when `0x013D1970 != 0` (save loaded). Candidate A adds
   state 0 → 3. The only work state 3 loses relative to the stock boot is
   state 1's zero-length slot alloc/free, the logo atlas load (`0xF000F1E3`) and
   `0x527A50(1)` (the destination byte is already 1 in the image). The title screen's own loader,
   font atlas (`0xF000F1E4`), menu panels (`0x527C80`/`0x527D50`), menu slots (`0x529820`) and
   save-exists check (`0x56F530`) all run inside state 3 / `0x52A760`.
   *Test:* launch with A+E; does the title/menu render, accept input, and start New Game/Load?
2. **The movie player's start/stop side effects.** `0x412A50` calls `0x406BF0(1)` (resets
   `0x406920()+0x298`), and the stop path calls `0x50AE00` (zeroes a 2D overlay block) and
   `0x5212E0(colour)` builds a 256-entry RGB gamma ramp (random fill, last entry `0xFFFF`) and
   applies it with device slot `+0x48` (`SetGammaRamp`). With A and D none of them run;
   F keeps both sides. State 3 re-initialises the 2D panels and fades, so this should be
   harmless — but it is the most likely source of a visual artefact or a stuck fade. Candidate F
   is the conservative choice if A shows trouble.
3. **Attract loop.** With A alone, 60 s on the title screen returns state 2 and plays `m_00`
   (that is the stock title/attract loop). Add E to stay on the menu. With D, the attract state
   is entered and left in two ticks (possible one-frame flash). With F, the attract movie is one
   frame of black.
4. **First-run / config screens.** The GOG config (`SH4Config.exe`, `dxcfg.exe`, `CheckSpec.dll`,
   `checkdx.dll`) runs before/around the exe, not inside the state machine; nothing in this pass
   changes it. The in-game "first run" work is the save check in the title menu (`0x56F530`) and
   the save list (`0x4FBCE0`), both called from state 3/4 and untouched.
5. **Movie gallery.** If the "Extras" screen replays `m_00` through the same player, F changes that
   replay too (one frame). D does not (different call site).
6. **Do not patch `0x013D1970`'s getter.** Returning 1 from `0x56F130` would also tell the
   save/load menus that a save is loaded (the pause menu uses it), which is broader than the
   skip.

Runtime test plan (for `sh4-runtime-test`):

* Build with A+E, one knob, everything else stock. Launch.
  Expect the title/menu within a few seconds; no KONAMI/logo screens; no `m_00` movie or its
  audio; state log shows `0 → 3` (the existing state probe), not `0 → 1 → 2 → 3`.
* Idle 90 s on the menu: it must stay (without E, `m_00` starts after 60 s — that is the control).
* New Game → gameplay; Load/Continue → save list / load; Extras → movie gallery; Quit → closes.
* A/B with B or C alone to confirm each still reaches the same menu (B after ~10 s of logos,
  C with the movie).
* Optional F run: confirm the first-frame skip and the graph release (no stuck audio).

---

## 5. Proposal — `data/sites.json` rows

**Applied in DLL 0.9.9:** A and E are in `data/sites.json` as `dev-skip-intro-boot` and
`dev-skip-intro-no-attract` behind `[dev] skip_intro` (default 0); smoke test in
`docs/validation/09-skip-intro-2026-11-29.md`. B, C, D and F stay proposals.

Not applied in this pass (the task forbids touching `data/sites.json`). If this becomes a knob
(e.g. `[dev] skip_intro = 1`, off by default), these are the rows the patch engine would need;
`signature_offset` is the site's byte inside the signature.

```json
{ "id": "skip-intro-boot-to-menu", "rva": "0x2CCF1", "va": "0x42CCF1", "section": ".text",
  "file_offset": "0x2BEF1", "width": 1, "original": "01", "patched": "03", "kind": "immediate",
  "signature": "A1 64 5A FD 00 85 C0 75 15 6A ?? E8 ?? ?? ?? ?? 83 C4 04 C7 05 64 5A FD 00 01 00 00 00 C3",
  "signature_offset": 10 }

{ "id": "skip-intro-movie", "rva": "0x2CDA2", "va": "0x42CDA2", "section": ".text",
  "file_offset": "0x2BFA2", "width": 2, "original": "74 12", "patched": "90 90", "kind": "branch",
  "signature": "E8 ?? ?? ?? ?? E8 ?? ?? ?? ?? 85 C0 ?? ?? 6A 03 E8 ?? ?? ?? ?? 6A 01 E8 ?? ?? ?? ?? 83 C4 08 C3",
  "signature_offset": 12 }

{ "id": "skip-intro-logos", "rva": "0x2CDC4", "va": "0x42CDC4", "section": ".text",
  "file_offset": "0x2BFC4", "width": 4, "original": "56 CD 42 00", "patched": "7E CD 42 00",
  "kind": "operand",
  "signature": "83 C4 04 C3 8D 49 00 ?? ?? ?? ?? 6A CD 42 00 74 CD 42 00 7E CD 42 00",
  "signature_offset": 7 }

{ "id": "skip-intro-movie-call", "rva": "0x1201B2", "va": "0x5211B2", "section": ".text",
  "file_offset": "0x1203B2", "width": 5, "original": "E8 E9 FF FF FF", "patched": "90 90 90 90 90",
  "kind": "code", "signature": "6A 00 ?? ?? ?? ?? ?? 83 C4 04 E9 C1 4A 03 00",
  "signature_offset": 2 }

{ "id": "skip-intro-no-idle-attract", "rva": "0x12A8AB", "va": "0x52A8AB", "section": ".text",
  "file_offset": "0x129AAB", "width": 1, "original": "48", "patched": "90", "kind": "code",
  "signature": "A1 A4 28 09 01 3B C3 74 06 ?? A3 A4 28 09 01", "signature_offset": 9 }

{ "id": "skip-intro-movie0-duration", "rva": "0x210078", "va": "0x610078", "section": ".data",
  "file_offset": "0x20DA78", "width": 4, "original": "00 80 0E 43", "patched": "00 00 00 00",
  "kind": "constant", "signature": "?? ?? ?? ?? 6D 5F 30 31 2E 70 61 63", "signature_offset": 0 }
```

---

## Appendix — how this was proven

* Ghidra MCP on program `/SH4/SILENT HILL 4.exe` (project `test`): `read_memory` for the handler
  table `0x611964`, the sub-state tables `0x654170`/`0x654164`, the movie name table
  `0x60FF78`/`0x610078` and the menu table `0x655138`/`0x65513C`; `disassemble_function` for
  `0x42CCD0`, `0x42CD40`, `0x42CDE0`, `0x42CE40`, `0x42CF10`, `0x519160`,
  `0x518E30`, `0x52A760`, `0x412A50`, `0x412EF0`, `0x412CA0`, `0x527A50`; `decompile_function`
  for the rest; `get_xrefs_to` for `0x01236D48`, `0x01236D4C`, `0x00FD5A64`, `0x013D1970`,
  `0x0065513C`, `0x010928A4`, `0x00655280`, `0x00ECB1B4`, `0x005211A0`; `get_function_xrefs`
  for the thunk call sites (`0x4CD480`, `0x4D2920`, `0x4E4A40`).
* File bytes: the PE section table was parsed from the file
  (`.text` VA `0x401000` raw `0x1B5294` at file `0x200`; `.rdata` VA `0x5B7000`; `.data` VA
  `0x5D5000` raw `0xD2D76` at file `0x1D2A00`), so every "original bytes" cell comes from the
  file at the reported offset, not from the decompiler. The `.data` tail (`0x00FD5A64`,
  `0x01236D48`, `0x013D1970`, `0x010928A4`, `0x0109289C`, `0x00ECB1xx`, `0x013DC324`,
  `0x013D68A8`) is beyond the raw data and is zero-initialised BSS.
* Local scripts (git-ignored): `local\pe_imports.py` (import table — `dshow.dll` provides the
  ole32/DirectShow entry points used by the movie player), `local\va_dump.py` (VA → file offset,
  hex dump, tables), `local\verify_skip_intro.py` (the six checks above).
