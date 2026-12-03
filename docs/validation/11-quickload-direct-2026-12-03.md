# Quick load without the title — 2026-12-03

Build: DLL 0.5.2 plus `[dev] quickload` (`d928d7f`) and the uncommitted `quickload = 2`, sha256
`fb8036f1…eee3eb`, exe sha256 `1f846769…6833`
Config: the owner's ini; the only change from the baseline run is `[dev] quickload = 1` → `2`
Baseline: `docs/validation/11-quickload-2026-12-03.md` (the load through the title)

## Why

The load through the title works but takes about 10 s from the key to play: quit fade, title
fade-in, load screen and its two messages (3 s + 1 s).

## How

The quit's teardown in the main loop is followed directly by `Present`. There the DLL reads the
slot and sets the state stack to `[4, 2, 998]`, the load screen's last step, which the game then
runs itself. Details: `docs/architecture/DLL.md`, "Quick save".

## What was run

One game run by the owner, 20:41–20:49, with the tick hunt recorder on
(`local/hunt/2026-12-03_204149`): Shift+F9 and the F9 list, worlds 6 and 1, walking between
scenes, a world change, menus, the rate key, and three quits to the title with two normal loads.

## Result

Nine direct loads (eight Shift+F9, one from the list), no fallback, no warning:

| Time | From | Slot → world/scene | Key to play | Heap after quit / in play (of 65 536 KB) |
|---|---|---|---|---|
| 20:42:24 | 6/1 | 28 → 6/1 | 1985 ms | 3774 / 22 632 |
| 20:43:06 | 6/1 (list) | 1 → 1/1 | 1984 ms | 4107 / 21 117 |
| 20:44:01 | 1/1 | 28 → 6/1 | 1938 ms | 4440 / 23 298 |
| 20:44:58 | 6/7 | 28 → 6/1 | 1984 ms | 4773 / 23 631 |
| 20:48:32 | 1/1 | 28 → 6/1 | 1937 ms | 5772 / 24 630 |
| 20:48:37 | 6/1 | 28 → 6/1 | 1984 ms | 6105 / 24 963 |
| 20:48:43 | 6/1 | 28 → 6/1 | 1969 ms | 6438 / 25 296 |
| 20:48:50 | 6/1 | 28 → 6/1 | 1969 ms | 6771 / 25 629 |
| 20:49:01 | 6/11 | 28 → 6/1 | 1985 ms | 7104 / 25 962 |

```
quickload: loading slot 28: directly (world 6 scene 1)
quickload: game heap after the quit: 3774 of 65536 KB
quickload: slot 28 read (2 calls) -> load screen state 998
quickload: slot 28 in play after 1985 ms (world 6 scene 1)
quickload: game heap in play: 22632 of 65536 KB
```

`states.jsonl` shows `[6, 2, 1, 0, 0]` → `[6, 2, 1, 0, 1..7]` → `[6, 2, 1, 2, 0..4]` after a direct
load, the same steps as after a load from the title. After direct loads the owner walked between
scenes (6/1 → 6/3 → 6/7, 1/1 → 1/2 → 1/1), changed world through the hole (6 → 10 → 1), used the
menus and switched the rate with F7 both ways. Owner: "Alt fungerte" (everything worked), for a
checklist that included comparing place, HP, items, weapon and map with a normal load.

## Interpretation

- About 1.1 s of the 2 s is the quit fade; building the world takes about 0.85 s.
- Each direct load leaves 333 KB on the game's heap. That is the game's own behaviour, not
  something the direct load adds: between the fourth and fifth direct load the owner also did two
  quits and loads by hand, and the heap grew by 3 × 333 KB. Both ways run `0x414A00` twice, and
  each run allocates the animation work again without freeing the old one. From 23–26 MB in play
  in world 6 there is room for roughly 100 more loads in one run.

## Still open

- The quick save's work buffer fix was not exercised in this run (it was in the next one,
  `docs/validation/11-load-memory-2026-12-03.md`). `sh4.sav` has the same sha256
  (`01fc3f74…f3fc`) before and after this run, so nothing was saved. The baseline run shows the old
  behaviour: a quick save at 20:25:43, after a load, without ", DLL work buffer", that is,
  through the pointer the load screen left behind.
- No direct load was started at 30 Hz (done in the next run: 2.8 s).
- Only worlds 1 and 6 were loaded. A cleared-game save (falls back to the title) was not tried.
