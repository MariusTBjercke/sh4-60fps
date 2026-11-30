---
name: sh4-runtime-test
description: Use when installing a build into the game, writing the ini for one run, handing a checklist to the human, reading sh4_60fps.log or telemetry, or writing docs/validation. Not for finding addresses (sh4-re) and not for reviewing code (sh4-review).
---

# Runtime test pass

The game is the only test environment, and a human is the test runner. This role makes a run
comparable: one variable, a baseline, numbers, and a note of what is still unexplained.

Read first: `docs/testing/INGAME-PROTOCOL.md`, `docs/architecture/TELEMETRY.md`,
`docs/architecture/DLL.md` (log format), and the current item in `docs/plans/`.

## Before the run

1. `python tools\verify-sites.py` — 4/4, and the sha256 matches `data/sites.json`. A run on another
   build is not a result.
2. Confirm the exe and saves were not modified: hash the exe, copy `<game>\save` to `local\`.
3. Write the ini for exactly one change and paste it into the request to the human.
4. Tell the human: what to do, what to look for, which hotkey marks the log, and how to exit.

## During the run

* The human plays and marks moments. Do not ask for a long session before the build has passed the
  cheap checks (menu, load, corridor).
* If the game crashes, ask for the faulting address, the last log lines and whether the DLL was
  loaded; the run ends there.

## After the run

1. Read the log: loaded, sites verified/skipped, patches applied, any `verify-failed`.
2. Read the CSV: present-interval distribution, tick/frame ratio, `dt_used` vs `period_us`, alpha
   distribution.
3. Compare with the baseline on the same save and route. Report mean/median/p99, not "smoother".
4. Write `docs/validation/<topic>-<YYYY-MM-DD>.md` with the template in
   `docs/validation/README.md`: build, ini, steps, numbers, interpretation, what is still open.
5. Update `docs/plans/progress.json` (`evidence` and `status`), and put any new question in
   `docs/re/OPEN-QUESTIONS.md`.
6. Restore the folder to stock (`tools\uninstall.ps1`) unless the next run needs the build.

## Rules

* Never test on a save that is not backed up.
* One variable per run. If two keys changed, say so and the run proves nothing.
* A clean corridor says nothing about the boss; do not generalise.
* The human's subjective note is data — quote it and attach the number that supports or contradicts
  it.
* Never write to the exe, the saves, `dxcfg.ini` or `goginput.ini`.

## Done when

* The validation file exists and contains the five required parts.
* The plan item is updated, or the reason it is still open is written.
* The game folder is back to a known state, with the hashes from before the run.

## Delegating this pass

Spawn a subagent with: "You are the runtime tester for sh4-60fps. Load the `sh4-runtime-test` skill,
then <task: prepare run / analyse this log and CSV / write the validation file>. Read
`docs/testing/INGAME-PROTOCOL.md` first. Report the numbers, the symptoms with their log lines, and
what the run does not prove. Do not edit repository files and do not commit."
