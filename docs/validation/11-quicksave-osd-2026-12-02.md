# Quick save message and list label — 2026-12-02

Build: as `11-flame-2026-12-02.md` (d3d8.dll sha256 `696ac87a…b0ae`); developer keys
`[keys] quicksave = F5`, `[dev] quicksave_slot = 30`, `[osd] quicksave = 1`,
`[dev] quicksave_label = 1`.

## What

- `[osd] quicksave`: after the quick save key the top-right box of `[osd] rate` says
  "Saved to slot N", or in amber why nothing was saved.
- `[dev] quicksave_label` (site `dev-quicksave-label`, `CALL 0x50B580` at `0x5700C5` in the list
  `0x56FF20`): the quick save slot's row reads "Quick save HH:MM" instead of the place name.

## Result

First run (label through the game's text parser `0x556730`): the save worked, the amber refusal
showed from a menu and the row was renamed, but the text was much larger than the place names.
Plain letters from the parser become fixed-width cells; the place names use the proportional
font (`0x100 - c`, what the parser gives after `\h`). The DLL now builds that glyph buffer itself
and calls `0x559E70` and `0x5573D0(0)` as `0x50B580` does. Lowercase works because the parser,
which ends a string at a raw `e`, is no longer used.

Second run:

```
13:19:57.775 quicksave: list label on (recorded: slot 30)
13:19:57.775 quicksave: key 0x74 writes save slot 30 (dev; free play only)
13:20:34.349 quicksave: slot 30 written (world 7 scene 4, 4 calls)
```

Owner: the row is now the same size as the others.

## Open

- Developer only; both keys stay off in the shipped ini.
