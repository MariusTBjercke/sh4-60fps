# Crash at the start of the last fight — 2026-12-05

Owner: in world 9 scene 1 (the room below the hole in room 302) Henry answered yes to jump into the second hole, and the game crashed.
DLL `a05d405d…`, 364/364 sites, the shipped `[tick]` set, 60 Hz. Run `local/hunt/2026-12-05_173303`; the quick save in slot 30 from 17:50:40
is world 9 scene 1, just before.

## What the log shows

```
17:51:38.696 WARN crash: exception C0000005 at 0043E775 (read 00000028), thread 14648, frame 53891
crash: eax=00000000 ebx=011BF2B0 ecx=011BF2B0 edx=00000000 esi=011BF6E0 edi=00000000 ...
crash: code at 0043E775: 8B 47 28 83 C4 0C 85 C0
crash:   esp+018  return 0044B381  (call 0043E670)
crash:   esp+050  return 00553880  (indirect call)      <- the entity walk 0x553850
```

The recording has one row of Eileen's last-fight update `0x44B110`: tick 53891, world 9 scene 2, slot 36, state 1, sub-state 0. That was her
first tick, and the game stopped in it.

## Why

`[tick] walkers` (site `tick-walkers-finale`, `finale_tick` in `src/patch.c`) holds every other tick at 60 Hz while she walks. On a held tick
it runs `0x445D50` and goes straight to `0x44B368`: the mover `0x441AE0`, then `0x43E670`, which looks up her current clip with
`0x55B740(work+0x124, work+0x128)` and reads `+0x28` from the result.

- State 1 is one tick: it sets the 300-tick wait and falls through into state 2, whose first step (`0x447240`, sub-state 0) picks her first
  clip with `0x43E240` (work `+0x128`).
- The stub held states 1 to 3. Tick 53891 is odd, so `flame_hold` held it: state 1 and `0x447240` did not run, `+0x128` had no clip,
  `0x55B740` returned NULL and `0x43E670` read `NULL+0x28` at `0x43E775`.

At 30 Hz nothing is held, and at 60 Hz it depends on the parity of the tick she is created on, so about half of the starts crash.

## Fix

`finale_tick` now holds only in states 2 and 3, never while the sub-state is 0 (the first tick of each step, in `0x447240` and in her walk
`0x449A60`), and never while `+0x128` is -1. Her wait (state 2, sub-state 1) and her walk (state 3, sub-states 2 and 3) are still held on
every other tick at 60 Hz, as before. Build `955bc2b2…`, 364/364 sites. Not yet seen in game.

## To test

Load slot 30 (world 9 scene 1) and jump into the hole at 60 Hz, twice if the first try works (each start has a different tick parity).
In the fight, the time Eileen takes from the start to the machine at 60 Hz and at 30 Hz (F11 at the start and when she gets there).
Workaround if it still crashes: F7 to 30 Hz before jumping, or `walkers = 0` under `[tick]`.
