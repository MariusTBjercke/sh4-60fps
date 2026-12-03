# Quick save key opens the game's save screen — 2026-12-03

Build: DLL 0.5.2 plus `[tick] spring`, `[tick] slug` and the uncommitted `[dev] quicksave_menu`,
sha256 `8793615d…d61b`, exe sha256 `1f846769…6833`
Run: the owner's ini plus `[dev] quicksave_menu = 1` (`quicksave_slot = 30`, `quicksave_label = 1`,
`[keys] quicksave = F5`, `[osd] quicksave = 1`). Two game runs.

## Why

The owner wanted F5 to open the normal save screen, so that every candidate found by the tick
hunt can get its own slot, instead of always overwriting slot 30.

## How

The red notebook in room 302 opens the save screen through the in-game menu, not through game
state 4 (that is the title's load screen). Found with the tick hunt's `states.jsonl`
(`local/hunt/2026-12-03_193029`): the menu word `0x0107BF54` goes -1 → 0 (request 1) → 1 for the
whole screen, then 8 → 0; the state stack does not change. The code path and what the DLL does are
in `docs/architecture/TICK-HUNT.md`, phase 6, and `docs/architecture/DLL.md`, "Quick save".

## Result

Log (`sh4_60fps.log`), first run, world 1 scene 1 (apartment):

```
quicksave: key 0x74 opens the save screen (dev; free play only); Shift + key writes the quick save slot
quicksave: save screen opened (world 1 scene 1)
quicksave: save screen closed after 22718 ms (world 1 scene 1)
quicksave: save screen opened (world 1 scene 1)
quicksave: save screen closed after 9391 ms (world 1 scene 1)
quicksave: save screen opened (world 1 scene 1)
quicksave: save screen closed after 19453 ms (world 1 scene 1)
quicksave: slot 30 written (world 1 scene 1, 4 calls, DLL work buffer)
```

Second run, world 6 scene 1 (apartment world):

```
quicksave: save screen opened (world 6 scene 1)
quicksave: save screen closed after 26297 ms (world 6 scene 1)
quicksave: save screen opened (world 6 scene 1)
quicksave: save screen closed after 11750 ms (world 6 scene 1)
quicksave: slot 30 written (world 6 scene 1, 4 calls, DLL work buffer)
```

Owner: the screen opens and saves as at the notebook, play continues afterwards, and loading the
save works. The row's place name is the game's own ("Return from Building World" for the save in
world 6), not "Quick save": the place label comes from `0x4D03C0` (the world in `0x013D81E0` and a
progress flag), as for a notebook save.

## Open

- Not tried at 30 Hz (F7) yet.
- Only free play in worlds 1 and 6; other worlds and an open save screen during a fade are not
  tried.
