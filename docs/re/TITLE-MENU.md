# Title / main menu at 60 Hz: what still runs per tick (2026-11-29)

Status: **implemented in DLL 0.9.18** as a 30 steps/s call fence on `0x52A4D0` plus a life-base
stub at `0x529FD9` (not the static constants of §3); see `docs/validation/09-title-menu-2026-11-29.md`.
Original status: static finding. Owner report after 0.9.17: the title/main-menu
background still "plays too fast" at 60 Hz. The 0.9.17 fix covered the selected-item pulse and the
fade-in (`docs/validation/09-title-menu-2026-11-29.md`); what it left uncovered is the **title's
drifting ash/particle field**, which is the one per-tick animation on that screen that no fix has
touched. Build
1.0.0.1, sha256 `1f846769…6833`. Every address below was read from the file bytes, not the
decompiler; nothing here is in `data/sites.json`.

## 1. The remaining fast layer: the title particle field

Title-only, and provably so by xrefs: the dispatcher `0x52A4D0` is called only from `0x52A760`
(`0x52AAD5`); `0x529930`, `0x529EF0`, `0x52A170` and `0x529DB0` are called only from `0x52A4D0`
(`0x52A4FF`/`0x52A50E`/`0x52A554`, `0x52A54A`, `0x52A54F`, `0x52A4FA`); the particle draw `0x52A560`
only from `0x52A760` (`0x52AAE7`).

```
state 3 handler 0x42CE40  --CALL 0x52A760 @ 0x42CEA8-->  0x52A760  (title per-tick handler)
  0x52A760 @ 0x52AAD5  ->  0x52A4D0   particle dispatcher   (DAT_01093ADC)
  0x52A760 @ 0x52AAE2  ->  0x529720   draw: black quad + grid + menu text
  0x52A760 @ 0x52AAE7  ->  0x52A560   draw the particle field
  0x52A4D0 @ 0x52A54A  ->  0x529EF0   spawn   (steady menu)
  0x52A4D0 @ 0x52A54F  ->  0x52A170   twinkle
  0x52A4D0 @ 0x52A4FF  ->  0x529930   integrate (also @ 0x52A50E, 0x52A554)
  0x52A4D0 @ 0x52A4FA  ->  0x529DB0   selection burst (state 2 -> 3 only)
```

`DAT_01093ADC` selects the branch. It is set to **1** by the last title intro state (state 12,
handler `0x5287D0`, writes at `0x52882D`/`0x52883D`), set to 2/3 on a menu selection
(`0x52A96C`, `0x52A4F0`) and to 0 on leaving (`0x52AAB8`) and at init (`0x52A71D`). The steady menu
is state 13 (`0x528850`, table `0x6551A0`) and does **not** touch it, so once the intro has finished
the `DAT_01093ADC == 1` branch — spawn, twinkle, integrate — runs **every tick**.

### 1.1 The sprite and the per-tick steps

Sprite struct (offsets read from the code): 0x44 bytes, pool of 0x400 pointers at `0x010929C8`,
handed out by the allocator `0x5298B0` (scan for a free slot, clear, `alive = 1`, `life = fps`;
returns 0 when the pool is full, and the spawner then skips that sprite):

| Off | Meaning | Written by |
|---|---|---|
| `+0x00` / `+0x04` | screen x / y | `0x529930` (integrate) |
| `+0x10` / `+0x14` | velocity vx / vy | `0x529930` (integrate), `0x529EF0` (spawn), `0x529DB0` (burst) |
| `+0x18` / `+0x1c` | acceleration ax / ay | `0x529EF0` (spawn) |
| `+0x30`..`+0x33` | RGBA bytes (the twinkle channel is `+0x30`) | `0x52A170` (every tick), `0x529EF0` (spawn) |
| `+0x34` | size scale, 1.0 at spawn | `0x529DB0` (×1.005 per tick) |
| `+0x38` | life, in **ticks** | `0x529930` (`DEC` per tick), `0x529EF0` (spawn) |
| `+0x42` | alive flag | `0x5298B0` (set), `0x529930` (cleared at life 0) |

`0x529930`, first of 8 unrolled copies, file bytes `0x529951`-`0x529980`:

```
0x529951  D9 00              FLD  dword ptr [EAX]          ; x
0x529953  D8 40 10           FADD dword ptr [EAX+0x10]     ; + vx
0x529956  D9 18              FSTP dword ptr [EAX]          ; x += vx
0x529958  D9 40 14           FLD  dword ptr [EAX+0x14]     ; vy
0x52995B  D8 40 04           FADD dword ptr [EAX+0x04]     ; + y
0x52995E  D9 58 04           FSTP dword ptr [EAX+0x04]     ; y += vy
0x529961  D9 40 18           FLD  dword ptr [EAX+0x18]     ; ax
0x529964  D8 40 10           FADD dword ptr [EAX+0x10]     ; + vx
0x529967  D9 58 10           FSTP dword ptr [EAX+0x10]     ; vx += ax
0x52996A  D9 40 1C           FLD  dword ptr [EAX+0x1c]     ; ay
0x52996D  D8 40 14           FADD dword ptr [EAX+0x14]     ; + vy
0x529970  D9 58 14           FSTP dword ptr [EAX+0x14]     ; vy += ay
0x529973  8B 78 38           MOV  EDI,[EAX+0x38]           ; life
0x529976  4F                 DEC  EDI                      ; life -= 1   (per tick)
0x529977  8B DF              MOV  EBX,EDI
0x529979  3B DA              CMP  EBX,EDX                  ; EDX = 0
0x52997B  89 78 38           MOV  [EAX+0x38],EDI
0x52997E  7F 03              JG   +3
0x529980  88 50 42           MOV  byte ptr [EAX+0x42],DL   ; alive = 0
```

No `dt`, no `1/fps`, no frame gate: one step per tick. The spawner `0x529EF0`:

```
0x529F13  81 E1 03 00 00 80  AND ECX,0x80000003   ; spawn gate, P = 1/4 per tick
0x529F20  0F 85 45 02 00 00  JNZ 0x52A16B         ; no spawn this tick
0x529F3A  F7 FE              IDIV ESI             ; ESI = intensity counter 4..16
0x529F3C  03 D6              ADD  EDX,ESI         ; count = rand % counter + counter (4..31)
0x52A106  D8 0D 6C 5B 5C 00  FMUL [0x5C5B6C]      ; vx = |sin| * 0.625
0x52A12D  D8 0D 68 5B 5C 00  FMUL [0x5C5B68]      ; ax = |sin| * 0.0125
0x529FD9  E8 72 0E 03 00     CALL 0x0055AE50      ; fps  ->  life = fps + rand % 30   (0x529FEF: IDIV 0x1e)
```

vy and ay are set to 0, so the particles drift **horizontally only**: spawn x = `(rand & 0x1ff) + 64`,
y = `(rand % 0x78) + 68`, quad 40 × 34.285713 px, first colour byte `((rand >> 1) & 0x1f) + 0x40`.
`0x52A170` re-randomises the twinkle byte `+0x30` for every live sprite every tick. The selection
burst `0x529DB0` gives every sprite whose life is < 2 a random kick of `sin·2.5` / `cos·2.5`
(`FMUL [0x005B7EDC]`, a shared constant) and multiplies `+0x34` by 1.005 (`FMUL [0x00655288]`,
`D7 A3 80 3F`) on the remaining ticks.

### 1.2 What that means per second

| quantity | 30 Hz (stock) | 60 Hz (today) | 60 Hz after §3 |
|---|---|---|---|
| spawn events / s (gate 1/4) | 7.5 | 15 | 7.5 |
| sprites per event | 4..31 | 4..31 | 4..31 |
| life (ticks → seconds) | 30..59 → 1.0..2.0 s | 60..89 → 1.0..1.5 s | 60..89 → 1.0..1.5 s (unchanged) |
| distance per second | `30·vx + 435·ax` px | double | same as stock |
| twinkle updates / s | 30 | 60 | 60 (cosmetic, §3 leaves it) |

So at 60 Hz the field is **twice as fast and roughly twice as dense**, which is what "the graphics
play too fast" describes. The old census missed it: the F6 call watch in the 0.9.17 pass watched
`0x565840`, which only draws the black quad (`0x5291F5`) and the menu text (`0x529251`). The
particles go through `0x563D20` (`0x52A560`) and the grid through `0x564210` (`0x552FA0`), so "the
rest is the grid" was never measured for the particle layer.

## 2. What is already correct — do not touch

* **Selected-item pulse** and **fade-in**: fixed by 0.9.17 (`0x5289AA` π/30 operand, `0x52A80F` 2.0,
  `0x52A841` 6.0). Fade-out step is `128 / fps` (`0x52A983`) and is already correct.
* **Grid distortion** (`0x5240E0` → `0x552F30`/`0x553290`/`0x552FA0`): the cross-fade timer
  `[obj+0x8C]` is incremented once per tick and compared with a duration set to `fps/2` ticks
  (`0x552EA0`), and the blend weights are linear in `cur/dur` (`0x553290`). The 0.9.17 pass measured
  a new distortion target every 2.000 s at **both** rates (`docs/validation/09-title-menu-2026-11-29.md`),
  so nothing here is per-tick-only.
* **Grid UV scroll** (`0x5233B0`): `local / (2 · fps · 30)` per tick, i.e. fps-scaled; the
  `|look| < 0.5` dead zone zeroes most of it on the title.
* **Title intro state durations** (states 1→13, table `0x6551A0`): measured equal within one tick.

## 3. Candidate fix: three static sites (plus one optional)

The motion is plain per-tick addition, so it cannot be `dll_operand`-scaled like the pulse. The
cheap, hook-free route is to halve what each tick adds, and halve the spawn gates so the density
follows. Both spawn constants have **exactly one reader each** (`0x52A106`, `0x52A12D`, both inside
`0x529EF0`), and both gates are in title-only code, so nothing else sees these writes.

| # | site VA | file off | original | patched | what |
|---|---|---|---|---|---|
| 1 | `0x5C5B6C` | `0x1C416C` | `00 00 20 3F` = 0.625 | `00 00 A0 3E` = 0.3125 | vx per spawn ÷ 2 |
| 2 | `0x5C5B68` | `0x1C4168` | `CC CC 4C 3C` = 0.0125 | `CD CC 4C 3B` = 0.003125 | ax per spawn **÷ 4** |
| 3 | `0x529F15` | `0x129115` | `03 00 00 80` | `07 00 00 80` | spawn gate 1/4 → 1/8 |
| 4 (optional) | `0x52A532` | `0x129732` | `0F 00 00 80` | `1F 00 00 80` | intensity gate 1/16 → 1/32 |

Sites 1–2 use `kind: constant` (in-memory `.rdata` write, as `dt-const-rdata` does); 3–4 are the
immediate of `AND ECX,imm32` at `0x529F13` / `0x52A530`, `kind: operand`. Suggested signatures — the
`.rdata` ones must match once inside `.rdata`, the `.text` ones once inside `.text` (all four checked
against the file for this pass):

| site | signature | start | offset |
|---|---|---|---|
| `0x5C5B6C` | `00 00 88 42 CC CC 4C 3C ?? ?? ?? ?? 92 24 09 42` | `0x5C5B64` | 8 |
| `0x5C5B68` | `00 00 B0 42 00 00 88 42 ?? ?? ?? ?? 00 00 20 3F` | `0x5C5B60` | 8 |
| `0x529F15` | `81 E1 ?? ?? ?? ?? 79 05 49 83 C9 FC 41 0F 85` | `0x529F13` | 2 |
| `0x52A532` | `81 E1 ?? ?? ?? ?? 79 05 49 83 C9 F0 41 75 06` | `0x52A530` | 2 |

**Why ax is ÷4, not ÷2.** A sprite's position after `m` ticks is `x(m) = m·vx + ax·m(m−1)/2`. At
60 Hz the same wall-clock time is `m = 2n` ticks, so the linear term needs `vx/2` but the quadratic
term needs `ax/4`: `(ax/4)·(2n)(2n−1)/2 ≈ ax·n²/2` (stock: `ax·n(n−1)/2`). Measured against the
discrete sequence: a sprite that travels 40.50 px over 45 stock ticks travels 40.64 px over 90
patched ticks (+0.3 %); with `ax/2` it would travel 53.2 px (+31 %).

Expected result: spawn rate, flight speed and density match stock; only the twinkle stays at twice
the rate and the life stays `fps + rand%30` ticks (1.0–1.5 s instead of 1.0–2.0 s, ≈17 % fewer live
sprites than stock — acceptable, and it errs on the side of fewer, not more).

**Alternative if exactness is wanted:** fence `0x52A4D0` to run only every other tick at 60 Hz (a
DLL hook) and redirect the life-base `CALL 0x55AE50` at **`0x529FD9`** (`E8 72 0E 03 00`) to a DLL
stub returning `fps/2`. That reproduces every per-tick step exactly, including the twinkle, at the
cost of a hook and a call redirect. The static sites above need neither.

Not covered: the selection burst (`0x529DB0`, velocity 2.5 at `0x5B7EDC` has 15 readers, growth
`0x655288`). It only runs during the short selection transition; if it looks fast it needs operand
repoints, not constant writes.

## 4. Confirming it in the running game

* `[debug] exec1 = 0x00529930` (0.9.12 mechanism): the log should show one call per tick — 30/s at
  30 Hz and 60/s at 60 Hz — which is the per-tick proof. `[debug] exec1 = 0x00529EF0` likewise.
* Title D3D draw count (the 0.8.3 census counters) at 30 vs 60 Hz: the live sprite count should be
  about 1.7× today (15 spawns/s × 1.25 s against 7.5 × 1.5 s), so the `0x563D20` particle draw count
  per frame should be clearly higher at 60 Hz than at 30 Hz.
* After the fix: ash drift speed and density visually equal at 30 and 60 Hz; the pulse/fade-in stay
  as 0.9.17 fixed them.

## 5. Not proven

* The 0x400 sprite objects are created once at title init (`0x529820`: 0x100 objects from
  `0x553A50`, 4 drawable parts each from `0x5539A0(…, 0x44)`), so the pool is fixed at 1024 and the
  allocator `0x5298B0` returns 0 when it is exhausted. How the 2D module maps those objects to draw
  calls was not traced.
* The life in seconds differs between rates even stock (`fps + rand%30` ticks: 1.0–2.0 s at 30 Hz,
  1.0–1.5 s at 60 Hz), so the stock effect is not perfectly rate-independent by design. That is why
  §3 leaves it alone rather than adding a fourth constant patch.
* Whether the owner's "graphics" also includes the selection burst or the grid; the grid is measured
  equal, so the ash field is the only uncovered per-tick layer left on the title.
* The RNG helper called at `0x5771A6` is used with `& 0x7fff`, i.e. 15-bit output. That is why the
  `0x80000003` / `0x8000000F` masks act as 1/4 and 1/16 gates (bit 31 of the composed value is always
  0). Re-check the RNG before re-tuning those masks.
