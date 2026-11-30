# Prior art

External claims are **leads, not facts**. Each entry says what it claims, where, when it was read,
and what it means for this project. None of these addresses are assumed to work on the GOG build.

## What is publicly known

| Source | Claim | Read |
|---|---|---|
| [PCGamingWiki — Silent Hill 4: The Room](https://www.pcgamingwiki.com/wiki/Silent_Hill_4:_The_Room) | Gameplay is capped at 30 fps; retail cutscenes at 15 fps. The "High frame rate" fix lists sh4modloader or Nemesis2000's wrapper, with the note: *"Extremely buggy. Henry can't move in attack stance and the final boss is unbeatable."* | 2026-11-25 |
| [SH4 Wrapper by Nemesis2000](https://community.pcgamingwiki.com/files/file/694-silent-hill-4-wrapper-by-nemesis/) | Wrapper plus an **experimental** 60 fps mod; `dinput8.dll` variant by Vetle for AV false positives. Older wiki revisions note it is **not compatible with the GOG release**. | 2026-11-25 |
| [sh4modloader — release 1.0](https://github.com/zealottormunds/sh4modloader/releases/tag/1.0) | v1.0 shipped "FPS Uncap Mod (Experimental, extremely buggy)". **v1.2 changelog: "Removed framerate hacks."** The repository publishes only a `Readme.txt`; the promised source did not appear. | 2026-11-25 |
| [Playground.ru — SH4 "60FPS" mod](https://www.playground.ru/silent_hill_4_the_room/file/silent_hill_4_the_room_60fps-1022617) | Experimental, many bugs including fatal ones; the axe sometimes misses; sound is slightly late. | 2026-11-25 |
| [PCGamingWiki community — SH4 on Windows 10 TH2](https://community.pcgamingwiki.com/topic/1797-silent-hill-4-windows-10-th2/) | The wrapper's 60 fps mode: Henry cannot move in attack stance, and a game-breaking bug in the final boss fight stops the game from being finished. | 2026-11-30 |
| [NeoGAF — SH 2/3/4 PC thread](https://www.neogaf.com/threads/the-silent-hill-2-3-4-pc-thread-a-guide-to-a-better-hd-collection.488899/page-10) | At 60 fps "attack animations are messed up". | 2026-11-30 |
| [PCSX2 forum — 60 fps codes](https://forums.pcsx2.net/Thread-60-fps-codes?page=62), [Gabominated/PCSX2](https://github.com/Gabominated/PCSX2), [PeterDelta/PCSX2](https://github.com/PeterDelta/PCSX2) | The PS2 60 fps patches are incomplete: "some things remain double speed"; PeterDelta's entry says it still needs "more speeds". No list of which systems. | 2026-11-30 |
| GOG Preservation Program update (March 2025) | The GOG build was changed (hauntings restored, new wrapper/`dxcfg`), so pre-2025 retail fixes do not address this exe. | 2026-11-25 |

## What that tells us

1. **Nobody has shipped a working 60 Hz version.** Two independent attempts reached "runs, but
   breaks gameplay", and the more recent one removed the feature rather than ship it. That is
   consistent with the analysis in `docs/re/TIME-BASE.md`: the four time knobs are easy, the
   tick-counted logic is not.
2. **The reported failures are gameplay logic, not physics.** "Can't move in attack stance" and
   "final boss unbeatable" read like state machines and encounter windows keyed to frames, which is
   what a doubled tick rate breaks first.
3. **Do not reuse their addresses.** The retail exe, the pre-2025 GOG exe and this 2025 build differ.
   Every address in this repository is verified against sha256
   `1f846769ebc68f953bbe29936f9475b6f9facdef19abdeb404cf71c358f26833`.
4. **There is a real hint in "sound slightly late".** If audio triggering is tick-driven, a higher
   tick rate doubles trigger frequency; if it follows a timer thread, it drifts instead. That is
   testable (`docs/re/OPEN-QUESTIONS.md` Q9) and belongs in the M1 telemetry.
5. **The known-good baseline is the GOG wrapper.** `dxcfg.ini` currently has `fpslimit=0` and
   `vsync=application`; the game's own scheduler is the only limiter. That makes an A/B measurement
   of the loop honest — see `docs/testing/INGAME-PROTOCOL.md`.

## Installed third-party pieces (context, not ours)

`<game>` currently contains GOG's `d3d8.dll` wrapper, GOG's `dinput8.dll`, and sh4modloader with the
`OTSMod` camera plugin (`plugins\OTSMod.dll`). A test build must not silently replace those; the
DLL design (`docs/architecture/DLL.md`) chains to the original module instead.
