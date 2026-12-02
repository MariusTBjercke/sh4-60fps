# Flame entities and looping scenes at the rock (world 3 scene 6) — 2026-12-02

Build: DLL 0.5.1 plus `[tick] wall_attack` (committed) and the uncommitted flame entry and
scene-lock loop changes, exe sha256 `1f846769…6833`
Run: the owner's save at the rock in world 3 scene 6 (the man on the stone, a row of candles),
shipped set; F7 between 60 and 30 Hz.

## Why

Owner report: the candles at the rock looked fast at 60 Hz, and F7 was refused with the
"cutscene" message although no cutscene was playing.

## Cause

**Candles.** A one-off scan of the entity slots showed ten slots (5–14) whose update callback
(`slot+0x404`) is `0x5461D0` itself, the flame step that `[tick] flame` already holds at its
call `0x508399` (`docs/validation/11-flame-2026-12-02.md`). The slot walker `0x553850` calls it
directly every tick, so these flames and their glow (`draw+0x14`, `draw+0x10`, both read by the
draw `0x546200`) stepped 60 times a second. `0x5461D0` is stored as a pointer in more than 50
places in the data (`D0 61 54 00`), so any scene can have such candles.

**Rate key.** The scene motion player (`0x560860`, run by `0x4F2BB0`) plays a short scene in a
loop while the player walks around: the frame float `0x01076DC0` ran 0 → 86–89 and started
over every ~2.9 s. `[tick] scene_lock` counts any moving scene frame as a cutscene
(`docs/validation/10-scene-lock-2026-12-01.md`), so the key stayed blocked.

## Fix

- Sites `tick-flame-entity-jmp-op` (`0x5461D0`, `8B` → `E9`) and `tick-flame-entity-jmp`
  (`0x5461D1`, rel32), knob `[tick] flame`: the function's first five bytes
  (`MOV EAX,[ESP+4]; PUSH ESI`) become a `JMP` to a DLL stub that returns on ticks where
  `frame × 30 / rate` does not change and otherwise runs those two instructions and continues at
  `0x5461D5`. This covers every way into the flame step; the `0x508399` wrapper agrees with it.
- `src/ticktoggle.c`, `poll_scene`: when the scene frame drops back while a scene runs, the run
  counts as a loop if it ended within 3 frames of the previous run's end. A loop does not block
  the rate key; a drop at a different frame is a new scene and blocks it again; the loop state is
  cleared when the scene frame stops for 30 ticks.

## Result

Log (`sh4_60fps.log`):

```
20:05:28.008 site tick-flame-entity-jmp-op ok    VA 0x005461D0  8B -> E9
20:05:28.008 site tick-flame-entity-jmp  ok    VA 0x005461D1  44 24 04 56 -> FB E4 DF 56
20:05:28.008 sites: 146/146 verified, 3 disabled
20:05:59.571 tick: cutscene running at frame 1374
20:06:05.540 tick: looping scene, rate key allowed at frame 1732 (scene ran to 89.0)
20:06:05.540 tick: cutscene ended at frame 1732
20:06:08.840 tick: stock 30 Hz simulation (rate key) at frame 1930: ... 92/92 sites switched
20:06:13.841 tick: 60 Hz simulation (rate key) at frame 2080: ... 92/92 sites switched
20:06:27.724 tick: new scene at frame 2913 (scene ran to 249.0)
20:06:33.756 tick: looping scene, rate key allowed at frame 3275 (scene ran to 89.0)
```

Owner: the candles look the same at 60 and 30 Hz; F7 works at the rock.

## Open

- The first loop of an ambient scene (about 3 s after it starts) still blocks the key.
- The "new scene … ran to 249" at 20:06:27 is not explained (a longer scene played once between
  two loops, or the frame jumped); the loop was recognised again 6 s later.
- A cutscene that starts right where an ambient loop would restart, at the same frame, would not
  be locked. Not seen.
- Other functions fixed through one call site may also be reached through data pointers; an
  audit is running (`docs/local/`).
