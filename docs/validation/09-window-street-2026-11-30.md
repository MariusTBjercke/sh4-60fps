# The street outside the apartment window at 60 Hz, 2026-11-30

Owner report (0.9.13, again on 0.9.23): looking out of the apartment window, the cars and people in
the street move clearly faster at 60 Hz than at 30 Hz (F7).

## Not the window-view machines

`0x54F990` and `0x54F770` (the functions noted for the window in `docs/re/UI-TICKS.md` §3.5) are
the random room-302 haunt events: `0x54F990` spawns model `0xF000F016` at y = -2000, waits a random
90–239 ticks, then moves it 15 units per tick (`0x69949C`) until -1200. They are tick-counted too
(Q23), but they are not the street.

## Census — DLL 0.9.23, `[debug] entities = 1`

Once a second the DLL logs every entity slot whose draw object moved (`[slot+0x408]+0x10`), with the
update callback `[slot+0x404]`. Owner run: load, stand at the window, 60 Hz for about 22 s, F7, 30 Hz
for about 24 s, F7, quit. Outside the window about 35 more slots are live and 20–35 move. Grouped by
callback (median over the samples, the switching seconds left out):

| Callback | Slots | 60 Hz | 30 Hz | Ratio per second |
|---|---|---|---|---|
| `0x54CD90` (cars) | 12 | 7652.9 units/s, 128.8/tick | 3543.6 units/s, 118.4/tick | 2.16 |
| `0x550300` (pedestrians) | 27 | 394.1 units/s, 6.52/tick | 204.8 units/s, 6.78/tick | 1.92 |
| `0x54FCE0` (haunt wrapper) | 1 | 405.2 units/s | — | — |

Equal per tick, double per second: both are pure per-tick movers.

## Code (Ghidra)

* **Cars `0x54CD90`.** State 0 sets up a car on a lane (tables `0x698570`–`0x698790`, cruise speed
  `+0x1F0`, speed `+0x1F4`). Each tick it ramps the acceleration `+0x1F8` (+0.2, +1.0, -0.05,
  -half the brake factor), brakes behind the car ahead (`+0x20C`) and at a stop line, then
  `speed += accel` and `position (+0x1E0) += speed × lane direction`, and sets the draw object with
  `0x419E00`. There is no dt anywhere. Drawing is a separate callback `0x54CD00` (`0x5538D0`, slot
  `+0x428`). *Corrected 2026-12-04: `+0x428` is the callback that runs when the slot is freed (`0x553AA0`), and
  `0x54CD00` releases the car's models. The fix does not depend on it.*
* **Pedestrians `0x550300`.** Each tick they follow a path of points: `position (+0x100) += speed
  (+0x180) × direction (+0xF0)`, with the direction steered towards the next point. The draw
  callback is `0x53FD10`. The spawner `0x5508A0` also calls `0x550300` directly a number of times to
  spread a new pedestrian along its path (a warm-up in steps).
* The update callback is stored by `0x5538A0(slot, callback)` from `PUSH imm32` in the spawners:
  `0x54E00A`/`0x54E10E` (cars), `0x55096E`/`0x550A10` (pedestrians). Ghidra shows no other
  references to the two callbacks, so nothing identifies these entities by comparing `+0x404`.
* The walker `0x553850` calls `[slot+0x404](slot)` with `ADD ESP,4` afterwards (cdecl).

## Fix — DLL 0.9.24, `[tick] street`

Four `dll_operand` sites (kind `immediate`) replace the pushed callback with a DLL wrapper:

| Site | VA | Original | Wrapper |
|---|---|---|---|
| `tick-street-ped-callback-a` | `0x55096F` | `00 03 55 00` | `street_ped_fenced` |
| `tick-street-ped-callback-b` | `0x550A11` | `00 03 55 00` | `street_ped_fenced` |
| `tick-street-car-callback-a` | `0x54E00B` | `90 CD 54 00` | `street_car_fenced` |
| `tick-street-car-callback-b` | `0x54E10F` | `90 CD 54 00` | `street_car_fenced` |

The wrapper forwards to the original on tick `n` when `floor(n·30/rate) ≠ floor((n−1)·30/rate)`
(frame counter `0x013DC324`, rate from the fps global `0x5D5248`): every tick at 30 Hz, every other
tick at 60 Hz, 30 per second at any rate. All street entities step on the same ticks. Because the
wrapper reads the rate itself, the sites stay patched at both rates (not in the F7 switch list), and
entities spawned before an F7 or menu switch keep working. The direct warm-up calls in the spawner
are not fenced (they are steps, not time). The game exe is not changed.

At 60 Hz the street then moves in 30 Hz steps, the same as stock. The walk and drive clips still
animate at 60 Hz through the animation timebase.

Verified 62/62 by RVA and `--search`. Agent smoke run (title only; the street needs the owner):

```
ini: ... tick.title=1 tick.street=1 tick.menus=1 dev.skip_intro=1
site tick-street-ped-callback-a ok    VA 0x0055096F  00 03 55 00 -> F0 3A AC 54
site tick-street-car-callback-a ok    VA 0x0054E00B  90 CD 54 00 -> D0 3A AC 54
sites: 62/62 verified, 3 disabled
patches: 59 applied, 3 disabled
```

## Owner check (0.9.24): verified

Owner: the cars and people outside the window "looked like the same speed" at 60 Hz and after F7.

## Still open

* If the 30 Hz steps look jerky next to the 60 Hz scene, the next step is to draw the street between
  steps (interpolate the draw position).
* The haunt events `0x54F990`/`0x54F770` (Q23) are still tick-counted.
