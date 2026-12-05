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

Measured on 2026-12-03 (`docs/validation/11-eileen-2026-12-04.md`): she changes state 2.00 times as
often and walks 1.58 times as fast at 60 Hz, then stands and waits for Henry, so she covers the same
distance. `[tick] eileen` runs her decisions on 30 ticks a second; her top speed, turning and
regeneration are then the same at both rates. Foot placement, arm and head turn
belong to the drawing. The feet and the head are in `[tick] eileen_pose` (built, not tested); the arm is still per tick.

`0x4ED000` is another character built from the same parts (`0x441AE0`, `0x43E670`), models
`0xF000F060`…; same speed, ramp (`0x4EC130`) and turn (`0x4EC610`) arithmetic. Who it is has not been
identified.

## 2. Enemies: dice rolls on every tick

`0x4215D0() < p` while a state lasts, as in the ghosts, wall enemies and slugs that are already fixed.
At 60 Hz the event comes twice as often per second. The same DLL wrapper (`rand × rate/30`) fits every
row but the one marked.

**Built 2026-12-04 as `[tick] enemy_rolls`** (`0x47564D` is in `[tick] crawler`), not tested in game:
`docs/validation/11-enemy-rolls-2026-12-04.md`.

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
| `0x47581D`…`0x475855`, `0x475B18`…`0x475B50` (`0x4755E0`, `0x475900`) | `+0x60` ± 0.05, 0…0.7 | the follow factor of the body chain `0x475BC0`, as the slugs' tail; callback `0x476170`. Built as `[tick] crawler` with the two turns per tick (`0x475766`, `0x475A5E`), not tested in game |
| `0x48A443` (`0x48A370`, slugs) | −0.05 | a trail point for every 0.05 of distance moved. No action |
| `0x480E68`, `0x474C12`, `0x474C7F`, `0x4AA1B4` | slerp with a constant 0.3–0.7 | read on 2026-12-05: the output is a goal and not the next input, so the rate does not matter. No action |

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

## 5. Objects timed by a tick counter (2026-12-04)

A subagent read the update callbacks of scenery and objects (`0x4D0000`–`0x546000`, `0x54B000`–`0x560000`), because
`idioms.py` had missed the rattling windows. It found 105 callbacks, about 70 of them installed only from
data, and read about 80. The bytes of the patch places below and the code around most of them were
checked against the exe afterwards. World and scene come from the subagent's reading of the spawn data; only
the rows with a session have been seen alive by the recorder. **Built the same day, not compared in the game:**
`docs/validation/11-coverage-2026-12-04.md`, keys `wanderer`, `street_spawn`, `objects` and `effects`.
No damage or hit window was found.

| Callback | What | Where | Per tick | 30 / 60 Hz | Fix |
|---|---|---|---|---|---|
| `0x4E0680` | a wandering character with dialogue, not identified | world 3 scene 20, first visit | wait `0x4E0133`, turn `0x4E02BB`, 2.5 units a tick `0x4E03CE` | waits 5–10 / 2.5–5 s, walks 75 / 150 units/s with the clip at stock speed | `0x4E06A6` (`FF 17 83 C4 08`) → `CALL` stub: on held ticks with state < 5 return 1 (`RET 8`). Not at the entry: it runs the clip step `0x4CDA90` |
| `0x54E1A0`, `0x550B10` | spawners of the street cars and pedestrians | the window in room 302 | `0x54E1CC`, `0x54E22E`, `0x550C27` | up to twice as many per second, less where a cap holds | wrapper as in `[tick] street`, at the pushes `0x54BA5B` and `0x54BA7F`; hold only when the state is not 0 (the installer calls the car spawner once itself) |
| `0x4DD550` | two parts of a travelling object, probably lift doors | world 5 scene 12 | the speed uses 1/fps, the position does not: `0x4DD911`, `0x4DD9BA` | about 1.7 / 1.2 s | both instructions → speed × 30/rate |
| `0x4D56A0` (from `0x4D5830`) | model `0xF000F016` drifts 500 units | world 1 scenes 1 and 2, first visit | 0.5 a tick, × 1.01 each tick | about 8 / 4 s | `CALL` at `0x4D5857` → stub that returns 0 on held ticks |
| `0x4EA710` | rotating object, possibly a searchlight | world 4 | largest turn per call to `0x4656E0`: `0x4E9DAF`, `0x4EA0EE` (1.875°), `0x4EA02D` (2.8125°) | 56 and 84 / 112 and 169 °/s | the three `PUSH imm32` × 30/rate |
| `0x4DBC90` | turns about one axis | world 5 scene 17 | 10° a tick, `0x4DBCAC` | 300 / 600 °/s | operand → DLL float |
| `0x4E58B0` | fades out during an event | world 8 scenes 2, 4, 5, 6, 10 | 0.025 a tick, `0x4E5A12` | 1.33 / 0.67 s | operand → DLL float |
| `0x4E7270` (section 4) | waits, then moves 8800 units | world 11 scenes 1–5 | `0x4E7343`, `0x4E7383`, `0x4E73B5` | moves in 2.9 / 1.5 s, the wait halves | wrapper at the push `0x4E74AD`, hold when the state is not 0 |
| `0x4E28E0` | blinking model (counter, draw `0x4E2900`) | world 6 scene 14 (`local/hunt/2026-12-03_210843`) | `INC` at `0x4E28EE` | 7.5 / 15 a second | hold at the entry |
| `0x4E3D20` | 22 or more objects that slide 215 units | world 7 scene 32 (`local/hunt/2026-12-03_233140`) | 40 units a tick, `0x4E3D83`, `0x4E3DB4` | 0.20 / 0.10 s | hold at the entry |
| `0x4E7B30` | a screen fade through `0x5659A0` | world 10 scene 1 | + 4 to 128, `0x4E7B3D` | 1.07 / 0.53 s | step 2 at 60 Hz |
| `0x4DF9C0`, `0x4E3330`, `0x4E3790` | sign of a camera shake | world 3 scene 7, world 7 scenes 13 and 14 | flips each tick | shakes at 15 / 30 Hz; length and size are right | low value |

Not entity callbacks:

- **Gamepad vibration** (`[tick] rumble`): `0x4F81B0` runs each tick and `0x4F80D0` takes one from the duration of the current step
  (`0x4F81A0`), so a rumble should last half as long at 60 Hz. The code that fills the
  patterns (`0x4F7DC0`, from the table `0x62FF50`) copies them as they are. Nobody has felt it yet.
- The player eased 20 % a tick to a fixed spot (`0x5424F0`, `[tick] approach`) and the interaction eye's closing
  animation (`0x4F4D1E`, `[tick] effects`). Left out: the street lamp flicker (`0x54DAF0`) and an image offset that
  halves per tick (`0x4F9BB0`).
- Not read in full (most call `1/fps`, see the validation file): `0x42F320`, `0x4305C0`, `0x430A70`, `0x431220`, `0x432740`, `0x4378C0`, `0x43BA60`, `0x44B3B0`, `0x44BDD0`,
  `0x571130` (installed from data, outside the modules above).

What `idioms.py` cannot see: integer waits, steps that go through the angle wrap `0x421440`, and the largest
step given to `0x4656E0`.

**Second round, 2026-12-05:** four subagents read the enemies, the player, the camera, effects and events. What they found, what was dropped and what is left: `docs/validation/12-second-round-2026-12-05.md`. Still only scanned: save and flag code, the collision and drawing code, inventory and notebook (30 Hz menus), about 1100 small functions in `0x4CD000`–`0x4F3FFF`.

## 6. Order of work

1. Eileen (section 1): done.
2. `0x4ED000` and `0x44B110` (Eileen in the last fight): built as `[tick] walkers`, to be tested.
3. The dice rolls (section 2) in one key, because they share one wrapper and one explanation: built, to be
   tested.
4. The `0x476170` enemy together with its roll, as the slugs were done: built, to be tested.
5. The other hauntings, section 5, the clip crossfade and most of section 4: built, to be tested.
