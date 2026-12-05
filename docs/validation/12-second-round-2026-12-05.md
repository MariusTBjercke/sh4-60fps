# Second round through the code for things that count ticks (2026-12-05)

Four read-only subagents read the parts of the exe that had only been scanned before: the enemies `0x45B000`–`0x4CCFFF`, the player,
weapons, camera and HUD, and scenery, effects and events. The main session then checked every finding below against the
disassembly before it became a site. **Nothing here has been tested in game yet.** The recordings so far (tick hunt, all sessions pooled) showed
no further counter that runs twice as fast, so these come from the code only.

DLL `1ae3e666…4dcb`, 363/363 sites ok (69 new). Keys: `walkers`, `grab`, `medallion`, `dogs`, `look_at`, `camera`, `henry` and `play_time` are new;
the rest went into keys that exist.

## Gameplay

| What | Where | 30 Hz | 60 Hz stock | Key |
|---|---|---|---|---|
| **Eileen in the last fight** (world 9 scene 2) walks by herself from z = 2800 to z = 650. Her update `0x44B110` is not the one of `[tick] eileen` and moves, waits and turns per tick | `0x44B1B8`, `0x44B373` | normal | there in half the time | `walkers` |
| **The character that follows Henry in world 2** (`0x4ED000`; who it is is not known, see below): runs 16 units a tick, turns 0.1 rad a tick, waits and hit times in ticks | `0x4ED0A8`, `0x4ED144` | 480 units/s | 960 units/s | `walkers` |
| **Shaking off a grab** (`0x53C250`): `0.5 × dt × (change of the stick)²` comes off the timer `0x010A1150`. A change of direction is one event, so dt does not belong there | `0x53C716` | 67 ms per reversal | 33 ms | `grab` |
| **Saint Medallion** (item 8, name from its behaviour; `0x53A8D0`): the damage to a ghost is at least 0.01 per tick | `0x53ABAB`, `0x53ABF4` | 0.3/s before the factor 1.5 or 4 | 0.6/s | `medallion` |
| Ghost `0x47CD20` decides to attack: `r1 × A` against `r2 × distance` | `0x47D09A` | about 1.3 s at 1000 units | 0.7 s | `enemy_rolls` |
| Ghosts come out of the wall (four kinds): p = 0.005 or 0.02 a tick | `0x485A03` | 6.7 s or 1.7 s | half | `enemy_rolls` |
| … and then start to chase, p = 0.1; a slug's twin of `0x489542`, p = 0.1 | `0x485170`, `0x4893EC` | 0.33 s | 0.17 s | `enemy_rolls` |
| Flying enemy rests before take-off: timer − rand() a tick | `0x4734D8`, `0x473F84` | 0.33 s | 0.17 s | `enemy_rolls` |
| Contact hit of `0x4CCA70` stays active for 2 ticks | `0x4CC9A2` | 67 ms | 33 ms | `enemy_rolls` |
| Dogs turn 1, 3 or 6° a tick (`0x48D560`) | entry | 90°/s at 3° | 180°/s | `dogs` |
| Dogs weave while they approach (`0x48D3E0`), 20 or 4 units a tick | `0x48D3FA`, `0x48D40A` | 1.0 s a sweep running | 0.5 s | `dogs` |
| Dogs give up the chase when they move less than 20 units a tick for a quarter of a second (`0x48D9C0`) | `0x48DA6D` | 25–31 % of full speed | 50–62 % | `dogs` |

## Looks, sound and feel

| What | Where | 30 / 60 Hz stock | Key |
|---|---|---|---|
| First-person view turns to an object, 10 % of the rest a tick (`0x4FFDA0`); the event waits for it. Also the pitch back to level | `0x4FFEEA`, `0x4FFEFD`, `0x4FFF0B`, `0x52DD5D` | 40° in 1.5 / 0.75 s | `look_at` |
| Third-person camera follows Henry's height: `v = d/dt × (\|d/dt\|/2000 − 0.1)` (`0x4FE510`) | `0x4FE7D8` | up to 4 times the speed | `camera` |
| Henry: idle animation after 540 ticks, breathlessness × 0.998 a tick, head turn (5 a + b)/6 a tick | `0x5385E7`, `0x538596`, `0x534150` | 18 / 9 s; about 20 / 14.5 s; time constant 0.18 / 0.09 s | `henry` |
| Film grain, noise and overlay move one level a tick to their targets (`0x432FE0`) | `0x4EFBF8` | 128 levels in 4.3 / 2.1 s | `effects` |
| Muzzle flash of Henry and of Walter, 3 ticks | `0x544730`, `0x4AA302` | 0.10 / 0.05 s | `effects` |
| A figure that fades when Henry comes near (world 6 and 8, scene 24): the step is fps × 0.00125 | `0x4E17EC`, `0x4E5397` | 0.89 / 0.22 s | `effects` |
| Smoke loses 1.5 % a tick after 60 % of its life | `0x436827` | 0.64 / 0.40 left after 1 s | `effects` |
| Rotating parts in world 9 scene 2 (`0x4E4C50`) | `0x4E4CCE` | 2.4 / 4.7 rad/s at most | `objects` |
| 17 screen fades with a constant speed (1, 4, 8 or 16 of 128 a tick) | `tick-screen-fade-const-*` | speed 1: 4.3 / 2.1 s | `screen_fade` |
| HP bar shakes 8 ticks after a hit | `0x50E5F2` | 0.27 / 0.13 s | `hp_bar` |
| Dog footsteps start when the clip frame equals a number, which holds for two ticks at 60 Hz | `0x48C2DA` | one / two starts | `dogs` |
| Dog head turn, 4° a tick | `0x48C9D0` | 120 / 240°/s | `dogs` |
| Stutter of `0x4BA0D0` (a haunting in its attack stance): ten clip jumps, one a tick | `0x4BA438` | 0.33 / 0.17 s | `enemy_rolls` |
| **Play time**: a number of ticks, shown as ticks / fps. The save list runs at 30 Hz (`[tick] menus`), so a game played at 60 Hz showed twice its time. The result screen uses the same formula | `0x4F7609`, `0x4F75DD` | right / doubled | `play_time` |

## How the larger ones work

- **`walkers`** uses the method of `[tick] eileen`. The call that begins a tick (`0x4EB960`, `0x445D50`) goes to a stub. On 30 ticks a second everything runs
  as stock. On the others the stub lets that call record the last position, puts back the speed and direction it clears, and goes on at the mover
  (`0x4ED143`, `0x44B368`), which gets the speed × 30/rate (`eileen_move`). In the last fight only states 1 to 3 are held; after that an animation moves her. As for Eileen, a hit that
  overlaps the follower only on a held tick is not seen.
- **`screen_fade`**: the calls go through the same 8.8 form as the other fades of that key. `0x565CD0` has one caller, which is already replaced, so a negative speed never reaches
  the stock code.
- **`play_time`** does not change the save file. The time is divided by the rate chosen with F7 (60 by default) instead of the menu's 30. A game that was partly played at 30 Hz, or without the mod,
  is shown with that part halved.
- Sites with a fixed number (`medallion`, `henry`, the HP bar) are switched by F7. The others read the rate.

## To test

- The last fight: time from when Eileen starts to walk until she arrives, at 60 and at 30 Hz.
- World 2 subway with the follower: does it keep up, turn and stop as at 30 Hz, and does it still take hits?
  The world 2 scene handler `0x4FA7A0` (table `0x62CDC4`, index world) starts it once, in scene 21, when
  bit 7 of `0x013D80C6` is set (it sets bit 2 of `0x013D80C9` first); it removes itself when bit 3 of
  `0x013D80C9` is set. The owner's recordings of 2026-12-04 (`local/hunt/2026-12-04_180202`, `_190654`,
  `_210714`) pass scene 21 three times in the second visit, with Eileen on her own update `0x44ADE0`;
  `0x4ED000` is in none of them. The first visit to the subway was not recorded.
- A grab by a ghost or a dog; a fight against ghosts and dogs; stairs (camera height); opening a chest in first person.
- The save list: does the time look right now?

## First run in game (2026-12-05)

The owner, 21 min with the tick hunt recorder (`local/hunt/2026-12-05_114730`), DLL `1ae3e666…4dcb`, all
keys of this round on, F7 used 64 times. Room 302 (chest at 60 and 30 Hz, one haunting cleared), the water
prison (the gentle slope by the wheel, world 4 scene 32; a ladder in scene 40, both rates), then the fight
with Andrew DeSalvo's ghost at 60 Hz only, which ended with Henry's death.

- Log: `sites: 363/363 verified, 4 disabled` (the interpolation site, the two `dt-const` sites and the
  dialogue wait left to `eileen`, all expected), no warning, no crash, `359 site(s) restored` at exit.
- First-person look-at at the chest (`0x010834C0` != 0): 0.57–0.95 s at 60 Hz (7 times), 0.67 and 0.90 s
  at 30 Hz. The same length at both rates; at 60 Hz without `look_at` it would be about half.
- Haunting 6 aged 28.6 a second at 60 Hz and 30.0 at 30 Hz (should be 30 at both); 4 → 5 cleared.
- The water wheel: 1.04 rad/s at both rates.
- The slope: height per horizontal distance 0.092–0.093 at 60 Hz and 0.096–0.097 at 30 Hz, walking
  speeds alike. Camera height not measured; the owner's view is the evidence.
- The ladder: Henry's position jumps about 1 280 units in one tick at the end of the climb, so the
  recording cannot time the climb itself.
- `0x487650` `+0x11C` flagged "step x2" is a sawtooth timer (`+= 0x614FF0` per tick at `0x487801`, reset at
  `0x487C2D`): 1/60 per tick at 60 Hz in every recording; its reset did not occur in the 11 s at 30 Hz. Not a bug.
- Andrew DeSalvo's ghost: one slot with update `0x47DBA0` in world 4 scene 40, 167 s at 60 Hz and none at 30,
  so nothing to compare yet. Compared in the second run below.
- The movie before the ghost (owner: "sometimes 30, sometimes 60"): no tick for 40.6 s at 12:04:30 on entering
  scene 40, the length of `movie\m_10.pac` (MPEG-1 640x480, 29.97 fps, 40.59 s by `ffprobe`). The player
  `0x412EF0` runs its own `PeekMessage` loop and draws and presents a frame per pass (`0x412CA0`); the
  scheduler and every patch site are outside it, so the rate does not reach the movie. The file itself
  changes pace: decoded at 80x60 grey (`ffmpeg … | dupes.py`), 0–13 s and 27–35 s show 5–9 new pictures a
  second (a held-frame effect, 76 % of frames repeat), 14–27 s and 35–41 s a new picture on every frame. That
  matches what the owner saw. All 14 movies are MPEG-1 at 29.97 fps. A 23.3 s gap at 12:08:18 is the game's
  load list after Henry's death (state 4, `[4, 2, 7]`), where no tick runs.

## Second run in game (2026-12-05, Andrew DeSalvo's ghost)

The owner, `local/hunt/2026-12-05_123134`, DLL `c100a579…` (this round plus the quick load in
`12-quickload-death-2026-12-05.md`), the fight with Andrew DeSalvo's ghost (world 4 scene 40, update `0x47DBA0`) for 141 s at 60 Hz and
108 s at 30 Hz. Log: 363/363 sites, no warning, no crash, 359 sites restored at exit.

- The report flags 4 -> 7 three times as often per second at 60 Hz. State 7 is the attack, set at `0x47D0F3` by `0x47CD20` (state 4): the
  ghost faces Henry within 30°, then attacks when `r1 × A < r2 × d` (d = distance from `0x46C1A0`; A = d up to 400, 40000 above, 20000
  in one branch), nothing blocks it (`0x4540B0` with 10.0) and d < 600. A / d is never below 1, so the chance per tick is `d / (2A)`; the
  `enemy_rolls` wrapper (rand × 2 on `r1` at 60 Hz, site `tick-enemy-roll-47d09a`) halves it exactly, which keeps the chance per second.
- Most of the extra transitions are visits of state 7 that end after one or two ticks (30 of 34 at 60 Hz, 7 of 9 at 30 Hz): the attack is
  given up at once and the ghost is back in state 4, at both rates. Attacks that last (>= 0.5 s): 4 at 60 Hz in 48 s within 600 units of
  Henry, 2 at 30 Hz in 25 s, **5.0 and 4.8 a minute**. The same.
- The two fights differ (closer at 60 Hz: state 4 at median distance 204 against 1473), so the other state counts in the report reflect the
  play, not the rate.


- **Slerps `0x480E68`, `0x474C12`, `0x474C7F`, `0x4AA1B4`**: their output is a goal, not the next input. They look the same at any rate. They were on the list for 120 Hz and are off it.
- Walter in all his states, the wall enemies and the boss fights: shots, stun, damage and regeneration use the frame time.
- `0x4B6D8D` (roll of 0.2): usually made once, so scaling it would make the enemy milder than stock.
- `0x534620` (covered by `[tick] move`) and the camera inertia `0x4FE890`: right in time.
- The strong attack, weapon wear, invulnerability, healing, haunting drain, candles and music fades: per second.

## Known and not fixed (small)

- The ghost's arm sway `0x46A415` and chain friction `0x46A5D7`, the chains of `0x4B8700` (`0x4B8F1B`), the ripple texture on the water prison (`0x4C2260`), the wait `0x47932A`.
- A 30-tick pause in an event in world 2 scene 18 (`0x4EF09A`) and one check 30 ticks after entering world 11 scene 7 (`0x4FA37E`).
- Henry's automatic walk ramp, knock-back smoothing, foot height, the picture glitch of hauntings (`0x568080`), the chainsaw's shake.
- `0x49B121` (`enemy_rolls`) is made once per clip loop, not per tick, so the wrapper halves it. With p = 0.0001 this does not matter.
- The water prison enemy `0x4ABF80` moved differently in the recordings; no cause was found in the code.
