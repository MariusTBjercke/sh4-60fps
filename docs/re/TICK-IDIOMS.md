# Code that may still be counted per tick

Result of `python -I tools\tickhunt\idioms.py` (tick hunt phase 3, `docs/architecture/TICK-HUNT.md`)
on build 1.0.0.1 with the 161 sites of `818eb53`, 2026-12-03, and a reading of the strongest hits.

**Everything here is read from the code. None of it has been seen or measured in the game.** (The
giant head's eyes, `0x4E2EB0`, were found by the owner and the recorder; they are fixed by
`[tick] giant_head`. The scan missed them, because it only listed random numbers that are compared.
It now also lists those used as a value, kind `rand`. Of those, only the callbacks without a frame
time in the scenery modules `0x4Dxxxx`–`0x50xxxx` have been read.)

A row becomes a fix only after a 60/30 Hz comparison, as in the other `docs/validation/11-*` files.
"Per tick" means: no `1/fps` (`0x55AE60`), `fps` (`0x55AE50`) or enemy dt (`0x45E890`) in it, and the
code runs on every tick while the state lasts.

## 1. Eileen (update callback `0x44ADE0`): most of her logic

Installed by `0x44B5B0`, once per entity tick. In her module (`0x43C300`–`0x44D000`) only two
functions ask for the frame time at all (`0x43C300`, `0x449E70`). Her work struct is `slot+0x408`.

| What | Where | Per tick | Expected at 60 Hz |
|---|---|---|---|
| Walking and running | `0x441AE0`: position += direction (`+0x180`) × speed `+0x190` (`FLD` at `0x441B24`), and the second vector `+0x1A0` × `+0x198` (`0x441B56`) | up to about 19 units while following (`0x4473A0`) | twice the speed |
| Speed ramp | `0x4473A0`: `+0x230` ± 0.05 / 0.01 / 0.1 (store at `0x447705`) | | reaches top speed in half the time |
| Turning while walking | `0x4473A0`: at most 0.08 rad | 2.4 rad/s at 30 Hz | 4.8 rad/s |
| Turning on the spot | `0x4478E0`: countdown `+0x220` from 25 or 30 (`0x447BDC`), step `+0x224` ± 0.005 | 0.8–1 s | done in half the time, before the clip ends |
| Wait before she moves on her own | `0x447240`: `+0x220` = 5–305 ticks (`0x447370`) | up to 10 s | up to 5 s |
| Health regeneration | `0x43FAB0`: health (through `+0x00`, the second player struct's HP `0x010A1348`) += 0.0025 (`0x43FADE`) | 0.075 per s | 0.15 per s |
| Her condition `+0x08` (0–1, higher is worse; `0x43E930` grades the smoothed `+0x0C` at 0.25 / 0.5 / 0.7) | `0x43FAB0`: −0.00005 or −0.00001 recovery (`0x43FB2B`), +0.0002 in state 5 (`0x43FB4D`), up to +0.00015 towards a floor `+0x10` | | recovers and worsens twice as fast |
| Fatigue-like counter `+0x30C` | `0x445D50`: −10, limit `0x2800` | | drains twice as fast; what fills it is `0x4473A0` |
| Foot placement | `0x43D120`, `0x43D290`, `0x43D3E0`: at most 4 units, blend +0.2 / +0.3 | | snaps twice as fast |
| Head look | `0x43D950`: weight ± 0.05, slerp 0.2 (`0x43DBDE`) | | turns her head twice as fast |
| Damage hold-off and sound timers | `+0xE0`, `+0xE2`, `+0x21C`, `+0x298`, `+0x354`, weapon `0x4456C0` (`+0x134`) | 15 and 30 ticks where read | half as long |

The haunting damage she takes (`0x539E40`, `0x53A8D0`) does use `1/fps`, so the rest of the balance
moves against a correct rate. Her condition matters later in the game, which makes this the first
thing to measure.

Not explained: the owner has played the hospital world with her at both rates and did not mention
her speed. She stops near Henry, so a doubled top speed is hard to see while she follows closely.
Measure before building anything: a tick hunt session in a world with Eileen, running away from her
for half a minute at each rate. Her position is in the work struct at `+0x1B0`…`+0x1B8`.

**Holding the whole callback to 30 updates a second is not the fix**: it draws her too.

`0x4ED000` is another character built from the same parts (`0x441AE0`, `0x43E670`), models
`0xF000F060`…; same speed, ramp (`0x4EC130`) and turn (`0x4EC610`) arithmetic. Who it is has not been
identified.

## 2. Enemies: dice rolls on every tick

`0x4215D0() < p` while a state lasts, as in the ghosts, wall enemies and slugs that are already fixed.
At 60 Hz the event comes twice as often per second. The same DLL wrapper (`rand × rate/30`) fits every
row but the one marked.

| `CALL` | Function (state table) | p | What it starts |
|---|---|---|---|
| `0x4B0013` | ghost `0x4AFE90` sub-state 2 (`0x616FB4`) | 0.001 / 0.0015 / 0.002 / 0.003, and > 0.99 | idle variations after a pause. Missed by `[tick] ghost_attack`. **Not with the same wrapper**: it also tests the top end (`> 0.99`), which a scaled value would pass half the time. Return a middle value on the extra ticks instead |
| `0x4B45B5`, `0x4B6DE7` | `0x4B4450`, `0x4B6BC0` (enemy `0x4B8700`, seen in world 6 scene 11) | 0.001, 0.01 | idle variation; change of behaviour |
| `0x47A8AA`, `0x47BB7B`, `0x47BEF6` | `0x47A760`, `0x47BAB0`, `0x47BD60` (table `0x615A88`) | 0.001, 0.05, 0.001 | idle variation; leaves a hold |
| `0x481A05`, `0x481F6B` | `0x481870`, `0x481DB0` (table near `0x615DAC`) | 0.001 | idle variation |
| `0x4BAACC`, `0x4BEF5D` | `0x4BA980`, `0x4BEB20` (table `0x6177D8`) | 0.001 | idle variation |
| `0x4971D8`, `0x499390`, `0x49AA87`, `0x49B121` | `0x496FF0`, `0x498F20`, `0x49A940`, `0x49AF50` (table `0x616910`) | 0.01, 0.01, 0.0001 + 0.0005, 0.0001 | idle variation, change of behaviour |
| `0x4C91E8` | `0x4C8DB0` (table `0x617CD8`) | 0.01 | change of behaviour |
| `0x4CAC72` | `0x4CAC70`, from `0x4CAE30` and `0x4CB260` (table `0x617D44`) | 0.002 + 0.002 | idle variation |
| `0x4CBC78` | `0x4CB8D0` sub-state 5 (table `0x617D44`) | 0.1 | picks the next place to go |
| `0x4ABA01` | `0x4AB8A0` sub-state 2 | 0.01 | back to the start of its cycle |
| `0x47564D` | `0x4755E0`, from `0x4760E0` (callback `0x476170`) | 0.002 | a pause, the same construction as the slugs' |
| `0x4882CE`, `0x4882EE` | `0x488270` sub-state 1 | 0.01 | next animation |
| `0x489542` | slug `0x489070` | 0.1 | the drop on Henry, once he is in reach |
| `0x485E35` | `0x485D90`, from `0x485F90` in four enemies' states | 0.05 | once its charge is full, acts on another enemy nearby (`0x4852B0`) |
| `0x4699F9` | `0x469960` | 0.03 | drips (visual) |

Rolls with p ≥ 0.15 were not read: they succeed within a few ticks at either rate. Rolls made once
when a state starts look the same in the list and are fine (checked and dropped: `0x47103F`,
`0x4730B7`, `0x47D1C5`, `0x498831`, `0x4A2510`, `0x4C6490`, `0x4BC0DB`, `0x489A02`).

## 3. Enemies: fixed steps

| Where | Step | What |
|---|---|---|
| `0x47581D`…`0x475855`, `0x475B18`…`0x475B50` (`0x4755E0`, `0x475900`) | `+0x60` ± 0.05, 0…0.7 | the ramp noted as open since 0.5.2. Same shape as the slugs' tail factor; callback `0x476170` |
| `0x48A443` (`0x48A370`, slugs) | −0.05 | not identified |
| `0x480E68`, `0x474C12`, `0x474C7F`, `0x4AA1B4` | slerp with a constant 0.3–0.7 | smoothing towards a target; differences last a few ticks |

## 4. Scenery and menus

| Where | Step | What |
|---|---|---|
| `0x54F824` (`0x54F770`) | `0x010A5904` + 0.0001 | an object that moves on a long sine, in the window view module |
| `0x54D04B`…`0x54D0BC` (`0x54CD90`) | −0.05, +0.2, +1 | street cars; `[tick] street` already runs this callback 30 times a second. No action |
| `0x4E7383`…`0x4E73B5` (`0x4E7270`) | y `+0x108` + speed `+0x10C` (100 per tick, or a speed that changes by −2 per tick to −250), and a wait of 32–287 ticks (`0x4E7343`) | an object that passes between y −1800 and 7000 again and again; not identified (its places are the table at `0x628700`) |
| `0x5010E0` | `0x010835D0` + 0.1 | a blend of 10 ticks in the camera module |
| `0x443310` | + 0.00161, + 0.00101, and a 0.03–0.05 flicker | a full-screen overlay |
| `0x4CCDC0` | `0x00FD1570` ± 6.4 | the notebook's fade; runs while a menu holds 30 Hz. No action |
| `0x463F90`, `0x464060`, `0x4651C0` | `0x00FD0B90` − 0.01 / + 0.005 | used by the slugs and many other enemies, not identified |
| `0x53859C` (`0x537C30`) | × 0.998 | Henry's breathing (known, `TICK-RATE.md` §5.2) |

## 5. Order of work

1. Measure Eileen (section 1). No new code is needed for that.
2. If she is twice as fast: position first (`0x441B24`, `0x441B56`), then turning and the ramp, then
   health and condition, each behind its own key.
3. The dice rolls (section 2) in one key, because they share one wrapper and one explanation.
4. The `0x476170` enemy together with its roll, as the slugs were done.
