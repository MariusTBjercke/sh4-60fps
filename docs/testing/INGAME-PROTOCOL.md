# In-game test protocol

The build is tested by a human playing the game. This document is the loop, the checklist and the
rules for calling something verified. It is written for both the human and the agent preparing the
build.

## The loop

1. **Agent prepares.** Build, verify the patch sites against the installed exe, write the ini for the
   test (one change from the previous run), and say exactly what to look for and which hotkey marks
   the log.
2. **Human runs.** Start the game from the same save each time, follow the route, mark observations
   with `F11` (it writes a `MARK` row to the telemetry CSV when `[telemetry] csv = 1`), exit
   normally.
3. **Agent reads.** Log + telemetry, compare with the baseline, write
   `docs/validation/<topic>-<YYYY-MM-DD>.md`, update `docs/plans/progress.json`.
4. **One variable per run.** If two things changed, the run answers nothing.

A run that crashes is still evidence: record the faulting address, the last log line, and whether
the DLL was loaded. Keep the dump in `local/` and the conclusion in `docs/validation/`.

## Capturing the framework's messages

The sh4modloader framework writes no log of its own; it reports plugin loading through
`OutputDebugString`. Start `python tools\capture-debug-output.py --out local\debug-output.log`
before the game, and read the file afterwards. That is how a run shows which plugins the framework
loaded.

## Baseline

Before any patch is judged, one run with `[core] enabled = 0` establishes the baseline on the same
save:

* present interval at stock 30 Hz (mean/median/p99) from the telemetry CSV (`frame interval` and
  `present_us` in `tools\analyze-telemetry.py`),
* the route's wall-clock duration,
* the tick counter at two known points in the route (`F11` marks them).

For a measured run set `[telemetry] csv = 1`, `dir = <repository>\local\telemetry` and
`flush_frames = 60`; the per-frame rows and the `MARK` rows are what the validation file quotes.

Every later run is compared against that, not against memory.

## Checklist

Run it in this order; the early items are cheap and catch broken builds before a long session.

| # | Check | Pass looks like | Why it is here |
|---|---|---|---|
| 1 | Main menu | Reaches the menu, no DLL error box | Load/verify path works |
| 2 | Load the standard save | Save loads, position and inventory unchanged | No accidental state change |
| 3 | Walk a measured corridor | Wall-clock time within ±3 % of baseline | dt scaling is sane |
| 4 | Run the same corridor | Same | Run speed uses a different path |
| 5 | Camera pan (look/rear camera) | Smooth, no tearing, no snap | First interpolation target |
| 6 | Attack, hold and release | Henry moves as in baseline; stance ends normally | The classic 60 fps bug |
| 7 | Door transition | Fade and load unchanged | Tick-counted transitions |
| 8 | Pick up an item, open inventory, read a note | No crash, text intact | UI path is tick-sensitive |
| 9 | Save and reload | Save identical, preview correct | Never corrupt a save |
| 10 | Cutscene | Plays; no double speed, no audio drift | The 15 Hz path |
| 11 | Enemy encounter | Movement and hit windows as baseline | AI and combat timing |
| 12 | Audio cue on a known step | In sync; no doubled footsteps | Trigger frequency |
| 13 | Exit the game | Clean exit, log flushed | Detach path |

Items 3–4 need the corridor length and the baseline time recorded in the validation file; that is
what makes "feels right" checkable.

## Rules

* Never test on a save you cannot lose. Copy `<game>\save` before the first run of a session.
* Never let a test build write to `<game>\SILENT HILL 4.exe`, the saves, or GOG's ini files.
* If the game crashes, stop; do not continue the checklist in the same process. A half-applied
  patch invalidates the rest.
* Record the exe hash in every validation file. A result from a different build is not a result.
* The human's subjective note ("smoother", "juddery at the door") is data: quote it, then attach the
  number that supports or contradicts it.

## Turning an observation into evidence

An observation is evidence when the file contains:

1. the build (DLL version + exe sha256),
2. the ini that was used,
3. the command or the human steps,
4. the numbers (or the log excerpt) that show the effect,
5. what is still unexplained.

`docs/validation/README.md` has the template.
