# Dialogue lines, subtitles and voice sequencing (static pass, 2026-11-29)

Build: GOG, file version 1.0.0.1, 2 793 472 bytes, PE32, image base `0x00400000`, no ASLR,
sha256 `1f846769…6833` (as in `data/sites.json`). Everything below was read from the installed
build in Ghidra (project `test`, program `/SH4/SILENT HILL 4.exe`) and cross-checked against the
file bytes. Nothing here was watched in the running game.

Question this pass answers: at a 60 Hz tick (`0x5D5248 = 60`, `0x5B7E80` left at 1/30) the
subtitles leave the screen too fast and Eileen starts her next dialogue block before the voice line
ends. Which timer does that, and is it raw ticks, `fps × N`, or audio-driven?

**Short answer.** The on-screen message/subtitle timer is a **float countdown in seconds** that is
decremented by `1/fps` every tick — it is **already wall-clock correct at 60 Hz**. Every dialogue
script counter I could find is armed with `fps × N`, `fps / 2`, `30.0 / fps` or an elapsed-time
delta, and the audio driver exposes a genuine elapsed-seconds field that the dialogue path
**never reads**. There is exactly one **raw-tick** display counter in the message code
(`0xFD200A`, armed to 10), and it is in the memo/message printer, not in the line-advance path.
So the reported symptom is **not** explained by the subtitle timer; the remaining suspect is
whatever starts the *next block*, and §7 says exactly which observation would pin it down.

---

## 1. Classification summary

| Timer | Counter | Increment / decrement per tick | Arming value | Class | 60 Hz verdict |
|---|---|---|---|---|---|
| Message / subtitle display | `0x0108CF68` (float) | `-= 1.0/fps` (`0x50BEB3`) | `(word & 0xFFF) × 1/60` s (`0x50B174`/`0x50B17A`) | seconds | **already correct** |
| Message blink phase | `0x0108CF6C` (float) | `+= 1.0/fps` (`0x50BF43`) | 0 on each message | seconds | **already correct** |
| Message step index | `0x0108CF64` (int) | set from the message word, not counted | `0x5587C0` → `(word >> 12) & 7` | state | n/a |
| Dialogue-script countdown | `0x00FD1EFE` (u16) | `DEC AX` = −1 (`0x4D5F10`, `0x4D5F66`) | `fps × 15`, `fps / 2`, `fps × 3 / 4 / 7` | seconds→ticks | **already correct** |
| Dialogue-script step | `0x00FD1EFC` (u8) | `INC` on each transition (`0x4D5F47`, …) | — | state | n/a |
| Memo / message printer | `0x00FD200A` (u16) | `DEC` −1 (`0x4D9DDA`) | `10` (`0x4D9786`, `0x4DA0A0`) | **raw ticks** | **2× fast** |
| Delayed action / SE entity | `[work+0x00]` (u32) | `+1` (`0x4D3E40`) | `[work+0x0C] = fps × N` (`0x4D3D70`) | seconds→ticks | **already correct** |
| sd / `.4sh` sequence clock | `0x1076CE0+0xE0` (float) | `+= 0x12E7C50` (`0x560A6E`) | `0x12E7C50 = 30.0/fps` (`0x5600B0`) | frames | **already correct** |
| Voice position (unused) | `0x7DC384 + src×0x68` (float) | `+= (QPC − start)/QPF` (`0x40DED0`) | start QPC at `+0x58` | audio seconds | correct, but not consulted |

Only the memo printer is a raw-tick timer. Everything on the spoken-dialogue path is
`fps`-scaled or seconds-based, and **nothing on that path is audio-driven** — no caller waits for
the stream to end (§2.3).

---

## 2. What the three suggested anchors actually are

### 2.1 `0x4D0190` / `0x4D0DB0` are proximity "interaction message" triggers, not subtitles

`FUN_004d0190` (`0x4D0190`) walks a list rooted at `0x013D8200`, filters each entry through
`0x4CF090` (`= [0x52B2A0(obj) + 0x58]`) and compares that with the player's current interaction
index, then derives the action mode from `0x52B230` (`= [obj+0x41C] + 6`, a u16) remapped by
`0x4D0D80` (four-entry table at `0x61851C`/`0x618520`, default 5), and calls
`0x4D0DB0(listEntry, entry, mode)`. `FUN_004d0db0` (`0x4D0DB0`) then takes a free entity slot
(`0x553A50`), installs the update callback `0x4D0CE0`, and spends `[slot+0x408][1] = 1/2/3` plus a
squared distance against a radius at `0x00FD1A50` / `0x00FD1A58`.

`0x4D0CE0` (a bare code label, not a Ghidra function) is the whole lifetime rule:

```
0x4D0CE0  8B 44 24 04           MOV  EAX,[ESP+4]          ; slot
0x4D0CE4  66 FF 80 10 04 00 00  INC  word ptr [EAX+0x410]
0x4D0CEB  66 83 B8 10 04 00 00 02  CMP word ptr [EAX+0x410],2
0x4D0CF3  76 09                 JBE  0x4D0CFE
0x4D0CF5  89 44 24 04           MOV  [ESP+4],EAX
0x4D0CF9  E9 A2 2D 08 00        JMP  0x00553AA0          ; free the slot
0x4D0CFE  C3                    RET
```

That is a **3-tick** (100 ms at 30 Hz, 50 ms at 60 Hz) lifetime on the prompt object. It is a
raw-tick counter, but `0x4D0190` re-creates the object on every in-range tick, so the shorter life
does not change what the player sees; it only re-arms the object twice as often. The *blinking*
interaction eye described in `docs/re/FIRST-PERSON.md` is a different counter.

`0x4D0190` has exactly one caller, `0x5301FF` inside `FUN_00530130` (the player
interaction/state machine), so this is the "press X to examine" prompt path, not the dialogue path.

### 2.2 `0x4EFB80` and `0x62BC64` are a 16-slot phase dispatcher

`FUN_004efb80` (`0x4EFB80`) is exactly:

```
FUN_00555c20();                        ; push the state index
FUN_0042bb90(&DAT_00fd5c30, 0x10);
i = FUN_00555c40();                    ; = DAT_01236D4C[DAT_01236D48]
if (table[i] != 0) { table[i](); FUN_00555c30(); return; }
FUN_00555c30(); FUN_00555c80();
```

The table `0x62BC64` is 16 dwords (file offset `0x229664`). Dumped from memory:

| Slot | VA | Slot | VA |
|---|---|---|---|
| 0 | `0x4EF960` | 8 | `0x4EF640` |
| 1 | `0x4EF980` | 9 | `0x4EF880` |
| 2 | `0x4EFA30` | 10 | `0x4EF660` |
| 3 | `0` | 11 | `0x4F81B0` |
| 4 | `0` | 12 | `0x4EF670` |
| 5 | `0x4EF7C0` | 13 | `0x4EF900` |
| 6 | `0x4EF870` | 14 | `0x4EF6D0` |
| 7 | `0x4F0990` | 15 | `0x4EF6F0` |

`0x4EF880` — the normal-play entity walk (`0x553850(4)`, `(8)`, `(0x10)`, `(2)`, `(0x40)`,
`0x52CFD0`, `0x50E010`) — sits at **dword slot 9**. `BINARY-MAP.md` calls it "phase 10"; that is the
*state value* written into `DAT_01236D48`, not the table index. The two numbers are different and
should not be used interchangeably.

Nothing in this dispatcher is time-based. It gates *which* entity categories are walked each tick,
so the dialogue entities it drives run once per tick — the tick-rate question is entirely inside the
callees (§4, §5).

### 2.3 Voice / stream playback, and the audio-driven primitive that exists

The game-level sound entry point is

```
FUN_0056eea0(type, refId, sampleRate?, vol?, panOrPos?, loop)
  0x56EEA0 … 0x56EEC8     find a free handle in the table at 0x013D1731 (0x2F entries × 8)
  FUN_0040bba0(refId, type, handle, …)         ; 0x40BBA0
FUN_0040bba0
  if (42999 < refId && refId < 0xA7FF) FUN_00412000(...)   ; "stream" branch
  else                                 FUN_00412360(...)
```

Note the stream branch is **unreachable**: `0xA7FF` *is* 42999, so `42999 < id && id < 42999` is
always false. The `stream`/`0x412000` path cannot be entered from the dialogue sound API in this
build. All voice lines go through `0x412360`.

The mixer driver keeps four sources per instance (`0x4116F0` rejects a fifth). Per source,
stride `0x68`, at `0x7DC338 + instance + source*0x68`:

| Offset | Field | Written by |
|---|---|---|
| `+0x00` | state byte (0 free, 1 start/paused, 2 playing) | `0x40DF70`, `0x40D0C0`, `0x40DED0` |
| `+0x04` | refId | `0x4116F0` |
| `+0x4C` | **elapsed seconds (float)** | `0x40DED0`, `0x40D0C0` |
| `+0x58` | start `QueryPerformanceCounter` (qword) | `0x40DF70`, `0x40D0C0` |

`FUN_0040ded0` (`0x40DED0`) is the accumulation:

```
elapsed += (QPC_now − [source+0x58]) / QPF   ; QPF at 0x7DC558 + instance
```

and `FUN_0056c2d0` (`0x56C2D0`) is a status/position query by refId (`0x40BB90` → value × 0.01).

**So an audio-driven wait is available** — a sound's elapsed seconds and its state byte are both
readable, from the game thread, by refId or by source. **No dialogue, message or subtitle code reads
either of them.** I checked every caller of `0x56C2D0`, `0x40BB90` and `0x40DED0`'s slot state; the
dialogue path only ever uses fire-and-forget play calls (`0x56C9B0`, `0x56CA70`, `0x56D6C0`,
`0x56C120`) and waits on its own countdowns.

That is the structural finding behind "Eileen starts the next block before the voice line ends":
**the sequencing is not audio-driven at all.** It is a countdown, and the countdowns are the only
thing that can drift.

---

## 3. The subtitle / message display timer (the real chain)

The on-screen message line is drawn at the bottom centre — in `0x50AF00` and `0x50BE60` the
`0x557660` call gets `x = screenWidth/2`, `y = screenHeight/2 + 0x9C` (396 on a 480-line screen),
align 3 (centre). This is the message/subtitle surface. Other text draws exist (`0x559E70` is the
generic "draw string at (x,y)" used by menus and the save/load screens, `0x50B5B0` is its
message-module wrapper); neither has a countdown. Chain for the message surface:

```
0x50C2A0(bank, messageId)              show a message
  0x50C440(bank, id)                  resolve the text pointer from the language bank table 0x5BF8A0
    0x5588A0(resource, id)            = resource + 2 + word[resource+2 + id*2]*2
  0x50AF00()                          arm / pop the message queue
    0x5587F0 / 0x558800 / 0x5587C0 / 0x5587D0 / 0x5587E0   read the message word fields
    0x557660(text, x, y, align, style)                     lay the text out (glyph walk, word wrap)
    0x5573D0(0)                                            reset the blink phase
    0x509DA0(text)                                         append the line to the draw list
  → [0x0108CF7C] = text, [0x0108CF60] = 1, [0x0108CF64] = mode, [0x0108CF68] = seconds

0x4EFBC0 → 0x50BE60()                  once per tick, from the main loop's post-tick frame work
  0x50BE66  CALL 0x55AE60              ST0 = 1.0/fps
  0x50BE6B  FSTP dword [ESP+0x4]       stored at [ESP+0xC] after `PUSH EBX`
  …
  0x50BEAD  FLD dword [0x0108CF68]
  0x50BEB3  FSUB dword [ESP+0xC]       timer -= 1.0/fps
  0x50BEB7  FST dword [0x0108CF68]
  0x50BEBD  FCOMP dword [0x005CE064]   compare with 0.0f
  0x50BECA  CALL 0x50AF00              expired → advance to the next queued message
```

### 3.1 Counter address and increment

* Counter: **`0x0108CF68`**, `float`, seconds.
* Decrement: **`1.0 / fps`** per tick, i.e. `FUN_0055AE60()` (`0x55AE60`, a live read of
  `0x5D5248`), not a cached constant.
* Expiry: `FST` + `FCOMP 0.0f` + `CALL 0x50AF00` at `0x50BEB7`–`0x50BECA`.
* Arm: **`(duration_word & 0xFFF) × (1/60)`** at `0x50B174`/`0x50B17A`, where
  `duration_word = DAT_01261C4C` is the word that follows the text terminator, captured by
  `0x557660` and returned by `FUN_005587E0` (`0x5587E0`: `return DAT_01261c4c & 0xfff;`).
* The countdown only runs for message modes 2 and 3 (`0x50BEA3`/`0x50BEA8` compare
  `[0x0108CF64]`); mode 1 waits for input and blinks the advance arrow using `0x0108CF6C`.

### 3.2 The constants, verified by file bytes

| VA | File offset | Bytes | Value | Used at |
|---|---|---|---|---|
| `0x5B74F0` | `0x1B5AF0` | `89 88 88 3C` | `0x3C888889` = 0.016666668 = 1/60 | `0x50B174 D8 0D F0 74 5B 00` |
| `0x5CE064` | `0x1CC664` | `00 00 00 00` | 0.0f | `0x50BEBD D8 1D 64 E0 5C 00` |
| `0x5B7E80` | `0x1B6480` | `89 88 08 3D` | 0x3D088889 = 1/30 (unchanged, sanity check) | — |

Instruction bytes, all read from the file:

```
0x50B174 (off 0x10A374)  D8 0D F0 74 5B 00        FMUL dword ptr [0x5B74F0]
0x50B17A (off 0x10A37A)  D9 1D 68 CF 08 01        FSTP dword ptr [0x108CF68]
0x50BE66 (off 0x10B066)  E8 F5 EF 04 00           CALL 0x55AE60
0x50BE6B (off 0x10B06B)  D9 5C 24 04              FSTP dword ptr [ESP+4]
0x50BEAD (off 0x10B0AD)  D9 05 68 CF 08 01        FLD  dword ptr [0x108CF68]
0x50BEB3 (off 0x10B0B3)  D8 64 24 0C              FSUB dword ptr [ESP+0xC]
0x50BEB7 (off 0x10B0B7)  D9 15 68 CF 08 01        FST dword ptr [0x108CF68]
0x50BEBD (off 0x10B0BD)  D8 1D 64 E0 5C 00        FCOMP dword ptr [0x5CE064]
0x50BECA (off 0x10B0CA)  E8 31 F0 FF FF           CALL 0x50AF00
```

### 3.3 Verdict

**`fps × N` / seconds — already correct at 60 Hz.** At 30 Hz the message lasts `N/60` s over `N/2`
ticks; at 60 Hz it lasts `N/60` s over `N` ticks. Doubling anything here would make it *wrong*.

Therefore the "subtitle leaves the screen too fast" the owner saw is almost certainly the **next
line replacing it early** (§4.4), not the display timer expiring earlier.

---

## 4. Dialogue-line sequencing: compiled line scripts

The per-scene dialogue/announcement sequences are **compiled into the exe** as small state machines
in `0x4D5E00`–`0x4D6700`. Each has

* a step index byte `0x00FD1EFC`,
* a shared countdown word `0x00FD1EFE`,
* a jump table (`FF 24 85 <disp32>`) at `0x4D5FE8`, `0x4D61CC`, `0x4D64A4` and `0x4D6618` — the
  four dispatchers are at `0x4D5F03`, `0x4D6014`, `0x4D621F` and `0x4D6578` (file offsets
  `0xD5103`, `0xD5214`, `0xD541F`, `0xD5778`; e.g. `FF 24 85 E8 5F 4D 00` at `0x4D5F03`),
* actions that are `0x50C2A0(bank, id)` message shows and `0x56D6C0` / `0x56C120` / `0x56C9B0`
  sound calls.

The state-0 arm at `0x4D5EF0`–`0x4D5F5F` is representative and shows the idiom:

```
0x4D5EFA  CMP EAX,4 / JA + JMP [EAX*4 + 0x4D5FE8]      ; step dispatch
step 0:
0x4D5F0A  MOV AX,[0xFD1EFE] / DEC AX / JG done          ; raw −1 per tick
0x4D5F21  PUSH 0 / PUSH 1 / PUSH 0 / PUSH 1.0f / PUSH 3 / PUSH 0x4EFE
0x4D5F3A  CALL 0x56D6C0                                 ; play voice/SE 0x4EFE
0x4D5F47  INC AL → [0xFD1EFC]                           ; next step
0x4D5F4E  CALL 0x55AE50                                 ; fps      (E8 FD 4E 08 00)
0x4D5F53  IMUL EAX,EAX,0xF                              ; fps*15   (6B C0 0F)
0x4D5F56  MOV [0xFD1EFE],AX                             ; timer = 15 s  (66 A3 FE 1E FD 00)
step 1:
0x4D5F66  DEC AX / JG done
0x4D5F73  PUSH 2 / PUSH 0x4EFE / CALL 0x56C120           ; stop/adjust the voice
0x4D5F88  CALL 0x55AE50 / CDQ / SUB / SAR 1              ; fps/2    (99 2B C2 D1 F8)
0x4D5F92  MOV [0xFD1EFE],AX                             ; timer = 0.5 s
step 2:
0x4D5FA2  DEC AX / JG done
0x4D5FAF  PUSH 0xCC / PUSH 4 / CALL 0x50C2A0             ; show message id 0xCC
```

### 4.1 Every `fps` read in `0x4D5000`–`0x4D7000`, and how it arms a timer

Scanned for `E8 <rel32 → 0x55AE50>`; 18 hits, all of which convert seconds to ticks:

| Site | Bytes after the call | Meaning | Class |
|---|---|---|---|
| `0x4D55B8` | `8B C8 69 C9 2C 01 00 00 B8 AB AA AA 2A F7 E9 D1 FA` | `IMUL ECX,ECX,0x12C` (300) then a ÷3 magic | seconds→ticks |
| `0x4D5EA1` | `0F BF 0D FE 1E FD 00 3B C8 7E 3B` | `CMP [0xFD1EFE], fps` | 1 s window, correct |
| `0x4D5F4E` | `6B C0 0F 66 A3 FE 1E FD 00` | `fps*15` | correct |
| `0x4D5F88` | `99 2B C2 D1 F8 66 A3 …` | `fps/2` | correct |
| `0x4D6021` | `99 2B C2 D1 F8 66 A3 …` | `fps/2` | correct |
| `0x4D606E` | `89 44 24 04 DB 44 24 04 D8 0D E4 79 5B 00` | `fps * 3.0` | correct |
| `0x4D60CE` | `… D8 0D 34 7D 5B 00` | `fps * 4.0` | correct |
| `0x4D612E` | `… D8 0D 74 7E 5B 00` | `fps * 7.0` | correct |
| `0x4D617E` | `99 2B C2 D1 F8 66 A3 …` | `fps/2` | correct |
| `0x4D6226` | `8B C8 B8 80 00 00 00 99 F7 F9` | `0x80 / fps` | correct |
| `0x4D6414` | `0F BF 0D FE 1E FD 00 99 2B C2 D1 F8 3B C8` | `CMP [0xFD1EFE], fps/2` | correct |
| `0x4D6430`, `0x4D657F`, `0x4D65DD` | `0x80 / fps` | correct |
| `0x4D6CB1`, `0x4D6CD1`, `0x4D6CFF`, `0x4D6D27` | table/index arithmetic (`MOVZX EDX, byte [0x5BBA69 + i*2]` …) | not a timer |

`0x5B79E4` = `00 00 40 40` = 3.0f, `0x5B7D34` = `00 00 80 40` = 4.0f and `0x5B7E74` =
`00 00 E0 40` = 7.0f (all read from `.rdata` as file bytes). Each is multiplied by `fps`, so they
are seconds→ticks conversions.

**No raw-tick arming in this family.** The raw `DEC AX` is always paired with an `fps`-scaled arm.

### 4.2 Delayed action / SE entity

`FUN_004d3e40` (`0x4D3E40`) is an entity whose update is a plain tick counter:

```
0x4D3E40  i  = [work+0x00]++            ; one per tick
          if (i+1 >= [work+0x0C]) { play [work+0x04] via 0x56C9B0 / 0x56CA70 / 0x56D6C0 }
```

and the constructor `FUN_004d3d70` (`0x4D3D70`) sets that threshold from fps:

```
iVar4 = FUN_004cf7c0(uVar1, 2);       ; script value N (seconds)
iVar5 = FUN_0055ae50();               ; fps
[work+0x0C] = iVar5 * iVar4;          ; N seconds worth of ticks
```

So the raw counter is again harmless: the threshold moves with the tick rate. This is the
mechanism Q20 saw as "delayed SE counters are tick-denominated" — correct as far as cadence goes.

### 4.3 The sd / `.4sh` sequencer

`FUN_004f2bb0` (`0x4F2BB0`) advances the sound-drama/`.4sh` player `0x1076CE0`:

```
0x4F2BB0  t = FUN_00560300(&0x1076CE0)                 ; = *(float*)(0x1076CE0+0xE0), 30-fps frame units
          if (t > seqEnd+1) → next sequence / bail
          if (t > seqEnd+2) → drain
          FUN_00560860(&0x1076CE0)                     ; advance
0x560860  …
0x560A6E  FLD  dword ptr [0x012E7C50]                  ; step
0x560A7x  if (FUN_004f19e0()) step += step             ; 2× mode
          time += step
0x5600B0  0x012E7C50 = 30.0 / (float)FUN_0055AE50()    ; live fps read
```

`0x5600B0` has exactly one caller, `0x4F1D65` inside `FUN_004f1d00` (`0x4F1D00`), which the sd
player calls each time a new sequence is initialised — so the timebase is **recomputed from the
live `0x5D5248`**, not captured once at boot. At 60 Hz the step becomes `0.5` and the sequence
runs at the same wall-clock speed.

`0x560310` dispatches each channel row through an entry table at `0x699C48` (ids 0–0x7F) and
`0x699D08` (ids 0x80–0x88), 12-byte entries `{id, fn@+4, fn@+8}`. For each row `0x560310` calls
`+8` first (resolve the target object from `row[1]`) and then `+4` with the interpolated time if the
resolve returned non-null. The `+8` functions seen are `0x5603E0`, `0x560410`, `0x560440`,
`0x560470`, `0x560480`, `0x560490`, `0x5604A0`, `0x5604B0`, `0x519220` and the stub `0x401010`;
the `+4` ones are `0x5605E0`, `0x5604C0`, `0x560720`, `0x560730`, `0x560740`, `0x560750`,
`0x5606E0`, `0x560660`. None of them carries a tick counter; they interpolate a value between two
keys by the channel fraction.

### 4.4 Consequence

Every wait on the dialogue path is either seconds (`1/fps`), `fps × N` ticks, or `30/fps` script
frames. **The next block cannot start "early" because a wait halved.** Two possibilities remain:

1. a wait that the script writes into a *data file* and that the engine interprets as raw ticks
   (no such interpreter found — `event_*.bin` is read with the sd/`.4sh` time in frames);
2. a **state change** that clears or replaces the message independently of the message timer — e.g.
   a second `0x50C2A0` call overwriting `0x0108CF7C`/`0x0108CF68` while the first line is still
   playing, or `0x50C220`/`0x50AE00` resetting the block.

`0x50C2A0` has 11 call sites; the ones reached from scripted dialogue are the `0x4D5Fxx` /
`0x4D60xx` family, and they all go through the same arm at `0x50AF00`. A second arm while a message
is live would silently reset `0x0108CF68`.

---

## 5. The one raw-tick display counter: `0x00FD200A`

The memo / message printer state block lives at `0x00FD1FF4`–`0x00FD200A`. `0x00FD200A` is a u16
countdown:

```
0x4D9770  FUN_004d9770  zero 6 dwords at 0x00FD1FF4, AND byte[0x13D8168],0xFE,
                        MOV word ptr [0x00FD200A], 0x0A
0x4D9D70  asks 0x56C2D0(&v, [0x00FD1FFC]) and 0x4D2040(v)
0x4D9DD0  FUN_004d9dd0  if (0 < [0x00FD200A]) [0x00FD200A]--
0x4D9DF0  sets the "page advanced" flag 0x00FD2005
```

Bytes, verified from the file:

```
0x4D9786 (off 0xD8986)  66 C7 05 0A 20 FD 00 0A 00   MOV word ptr [0x00FD200A], 0xA
0x4DA0A0 (off 0xD92A0)  66 C7 05 0A 20 FD 00 0A 00   MOV word ptr [0x00FD200A], 0xA
0x4D9DDA (off 0xD8FDA)  66 FF 0D 0A 20 FD 00         DEC word ptr [0x00FD200A]
   preceding:            66 83 3D 0A 20 FD 00 00 7E 07  CMP word ptr [0x00FD200A],0 ; JLE +7
```

`0x4D2580` is the reset that arms it (`CALL 0x4D9770`, `CALL 0x4D97A0`, `AND` the flag bits
`0xF5`/`0xFB` into `0x13D8160`/`0x13D8161`, `CALL 0x4D4420`, then `[0x13D81E0] = [0xFD5A9C]` when
that is non-zero and not 10). `0x4D25D0` is a bare thunk `JMP 0x4D9DD0`, i.e. the decrement is
registered as a callback rather than called directly.

**Class: raw ticks.** 10 ticks = 0.333 s at 30 Hz, 0.167 s at 60 Hz. This is the only display
timer in the message code that halves at 60 Hz, and it is the one thing here that a re-time
patch should touch.

Caveat: this is the memo/document printer, not the spoken-dialogue subtitle. It should be
doubled for correctness, but on its own it will not change Eileen's dialogue pacing.

### 5.1 Candidate patch (`data/sites.json` has no entry; proposed only)

Two arms, both must be patched or the second re-arms the wrong value.

| Site | VA | File offset | Original | Patched | Width |
|---|---|---|---|---|---|
| `msg-printer-ticks-arm-a` | `0x4D978D` | `0xD898D` | `0A` | `14` | 1 |
| `msg-printer-ticks-arm-b` | `0x4DA0A7` | `0xD92A7` | `0A` | `14` | 1 |

Masked signatures, each verified **unique** in the file (a full byte scan of the image with the
mapping `.text` = VA − `0x400E00`):

| Site | Signature | Sig. offset | Matches |
|---|---|---|---|
| arm A | `80 25 68 81 3D 01 FE 66 C7 05 0A 20 FD 00 ?? 00 5F C3` | 14 | 1 at `0x4D977F` |
| arm B | `66 C7 05 0A 20 FD 00 ?? 00 5F B8 01 00 00 00 C3` | 7 | 1 at `0x4DA0A0` |

Scope: **this site must only be enabled together with `fps_global = 60`.** At 30 Hz it doubles the
printer step from 0.33 s to 0.67 s, which is a behaviour change, not a fix. It is a diagnostic
candidate for the "message/subtitle timers are raw ticks" hypothesis, not a confirmed cause of the
owner's dialogue report (§7.3).

---

## 6. Corrections to the existing map

* `docs/re/FIRST-PERSON.md` §5.4 says "start from the message module (`0x4D0190`, `0x4D0DB0`, …)".
  Those two functions are the proximity **interaction-prompt** trigger (§2.1), not the text/subtitle
  display. The display is `0x50C2A0` → `0x50AF00` → `0x50BE60` (§3), and the dialogue line scripts
  are `0x4D5E00`–`0x4D6700` (§4).
* `docs/re/BINARY-MAP.md` and `docs/re/OPEN-QUESTIONS.md` Q21 label `0x4EF880` "phase 10". In the
  table at `0x62BC64` it is **dword slot 9**; 10 is the value in `DAT_01236D48`, not the index.
  Both numbers are useful, but the table slot is the one that indexes code.
* Q20's "delayed SE counters are tick-denominated" is correct as an observation but not as a bug:
  `0x4D3D70` converts the script's seconds into ticks at creation time.

---

## 7. Not proven, and what would settle it

1. **Which call site replaces the subtitle when Eileen's next block starts.** The message timer is
   provably correct, so the replacement must be a second `0x50C2A0` arm (or `0x50C220`/`0x50AE00`
   reset) arriving while the current line is live. *Runtime:* break `0x50C2A0` and log
   `(bank, id, [0x0108CF64], [0x0108CF68])` for one Eileen conversation at 30 and at 60 Hz. If a
   new arm arrives before `0x0108CF68` reaches 0, the call site is the answer; if the arms are the
   same and only the interval differs, the interval comes from a script timer that must then be
   traced from `0x4D5EF0`-style step code.
2. **Whether `0x00FD200A`'s decrement runs once per tick.** `0x4D25D0` is a bare thunk; what
   registers or calls it is not established statically. *Runtime:* a breakpoint on `0x4D9DDA` and a
   count of hits per second while a memo is open.
3. **Whether the memo printer is ever used for spoken dialogue.** `0x4D9770` is reached from
   `0x4D2580`; the callers of `0x4D2580` were not enumerated.
4. **The dialogue line's intended duration unit.** `(word & 0xFFF) × 1/60` is what the code does;
   whether the designers meant 30 fps frames (making the constant wrong at *any* rate) is a data
   question, answerable by checking a known line against its voice length in `message_*.bin`.
5. Nothing here was verified in the running game. The 0.9.x runs in
   `docs/validation/09-tick60-first-build-2026-11-29.md` are the only runtime evidence, and they
   show the symptom without instrumenting any of these addresses.

## 8. Method notes for the next pass

* `search_functions_enhanced` with `regex=true` and `^FUN_004d5[0-9a-f]{3}$` is the cheap way to
  enumerate a module; `list_functions` is paginated by name and useless for address ranges.
* The dialogue scripts are found with `FF 24 85` (`JMP [EAX*4 + table]`) and then read at the
  jump table; the `fps` reads are found with `E8 <rel32 → 0x55AE50>`.
* Raw-tick arms are `66 C7 05` (`MOV word ptr [global], imm16`) — there are only **50** in the
  whole image, and only 24 with a non-zero immediate. Enumerating them is faster than guessing.
* `MOV`-operand searches match `dword ptr` when you filter for `word ptr`; use the byte pattern
  instead.

---

## 9. Runtime correction (owner run, DLL 0.9.10)

The owner's probe run (`docs/validation/09-dialogue-2026-11-29.md`) corrects §3 and §4.4:

* A subtitle line is shown by `0x50B2A0`: state `0x0108CF60 = 8`, text pointer **`0x0108CF78`**
  (`0x0108CF7C` is zeroed). The countdown `0x0108CF68` is not used for these lines.
* `0x4D1E70` (reached from `0x4D1F60`) plays a subtitle table `{s16 bank, s16 id, float s}` at
  `[0xFD1A94]` with `fps × s` ticks per entry; rate-correct.
* Eileen's lines come from the **actor block player `FUN_0044C3E0`**: the block wait
  `wait × 30 / 30` at `0x44C4D2` (`IMUL ECX,ECX,0x1E` + `/30` magic) is counted in raw ticks. That is
  the 60 Hz bug. Fixed by site `tick-actor-line-wait` (`0x44C4D4` `1E` → rate) in DLL 0.9.11.
