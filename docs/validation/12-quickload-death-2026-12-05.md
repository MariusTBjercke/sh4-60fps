# Quick load while Henry dies, after the death and at the title — 2026-12-05

Owner's request: the developer quick load (`[keys] quickload`, F9 in the owner's ini, `[dev] quickload = 2`) should work from the moment
Henry's health is gone, through the game-over sequence and at the title, so a test can be repeated without waiting for the death.
Before this change the key was refused there: `quickload: not now (an event or cutscene is running)` at 12:07:59 in the run below.

DLL `c100a579…` (installed with `tools\install.ps1` on 2026-12-05 12:28), 363/363 sites ok. Owner-tested the same day (see the end).

## What the death looks like

From the owner's run of 2026-12-05 (`local/hunt/2026-12-05_114730`, the fight with Andrew DeSalvo's ghost, world 4 scene 40, at 60 Hz) and
`sh4_60fps.log`:

| Clock | What | Player state `0x010A1134` | Stack `0x01236D4C` |
|---|---|---|---|
| 12:07:57.58 | health gone, death clip 98 starts (230 frames) | 100 | `[6, 2, 1, 2, 2]` |
| 12:07:59.39 | F9 pressed: refused (state >= 100) | 100 | same |
| 12:08:04.66 | end of the clip | 101 | same |
| 12:08:05.03 | the game's own exit | 101 | `[6, 2, 1, 3]`, then `[6, 2, 2]`, `[6, 2, 3]`, `[6, 3]` |
| 12:08:10.45 | title (state 3) | – | `[3, 0, 0]` … `[3, 2, 3]` at 12:08:12.70 (waits for a choice) |
| 12:08:16.93 | "Load" chosen: the game's load list | – | `[4, 2, 7]`; no tick runs while it is open (23 s gap in the recording) |

The quit fade `0x0107BF60` stays 0 through the death; the exit is the game state's own (state 6 sub-states 2 and 3), not the main loop's
quit fade.

## What the key does now (`src/quicksave.c`, `quickload_key_outside_play`)

| Where | Test | Key alone | Shift + key |
|---|---|---|---|
| Henry dying | HP `0x010A0F28` <= 0, player state 100 or 101, stack `[6, 2, 1, n]` with n not 0 or 3, no menu, loop fade 0 | teardown now, then the title's Load list | teardown now, then the latest slot (direct with `quickload = 2`) |
| After the death | HP <= 0 and `[6, 2, 1, 3]`, `[6, 2, 2..]` or `[6, 3]` | wait for the title, then Load | wait for the title, Load, the latest slot |
| Title | stack `[3, …]` | Load | Load, the latest slot |
| The game's load list | `[4, 2, 7]` | (already open) | the latest slot |

"Teardown now" writes the quit fade's last state (`0x0107BF60 = 3`, overlay alpha `0x00ED5770 = 0x80`, `0x0062FFE0 = 1`). The main loop then
runs its quit teardown (`0x415163`–`0x4151B7`) after the next tick (`0x42D1A0` is called at `0x4150EA`, the fade is read at `0x415110`). The
normal fade would take 32 loop passes (alpha + 4 to `0x80`, `0x415141`), and the game's own exit could start inside it; with the last state
written the window is one tick, as it is at the end of the free-play quick load. The teardown and everything after it are the free-play quick
load's (`docs/validation/11-quickload-direct-2026-12-03.md`).

After the game's own exit the DLL writes nothing until the title: the load goes through the title even with `quickload = 2`, because the
direct load relies on the main loop's teardown, and the game-over exit is a different path that has not been compared with it.

Shift + key needs the card directory's latest slot (`0x0107C1A4`) to be a used slot; after a fresh start at the title it may not be read yet,
and the key says so ("Quick load refused: load a save first"; the log adds that the key alone opens the list). The first
version said "no latest save; the key alone opens the list", which was cut at 63 characters and showed the `;` as `?` (owner, 2026-12-05).

## To test

1. Die (or let an enemy kill Henry) and press Shift + F9 while he falls: the screen goes black at once, the latest save loads.
2. The same with F9 alone: the title, then the game's load list.
3. Press Shift + F9 after the fall, while the screen fades to the title.
4. At the title: F9 opens the load list, Shift + F9 loads the latest save.
5. In the game's load list: Shift + F9 loads the latest save.
6. Free play F9 and Shift + F9 as before.

What to look for in `sh4_60fps.log`: `quickload: Henry is dying …`, `quickload: after the death …`, `quickload: from the title …`, then
`quickload: slot N in play` or `quickload: the load list is open`; no `quickload: stopped`.

## Owner's test (2026-12-05 12:31–12:39)

Owner: "it seemed to work very well". From `sh4_60fps.log`:

```
12:35:29.540 quickload: Henry is dying (player state 100, stack 6 2 1 2): loading the latest save (world 4 scene 40)
12:35:29.566 quickload: slot 30 read (2 calls) -> load screen state 998
12:35:30.767 quickload: slot 30 in play after 1235 ms (world 4 scene 32)
12:37:43.575 quickload: Henry is dying (player state 100, stack 6 2 1 2): to the load list (world 4 scene 40)
12:37:47.257 quickload: the load list is open
12:38:16.222 quickload: from the title: latest save
12:38:17.656 quickload: load list -> slot 30          (in play 12:38:21.8)
12:38:32.822 quickload: from the title: load list
12:38:34.256 quickload: the load list is open
12:38:43.722 quickload: from the load list: slot 30   (in play 12:38:47.9)
```

No `quickload: stopped`, no warning. Not exercised: a key press during the game's own exit after the death (the "after the death" row).
