---
name: sh4-review
description: Use when a change looks finished, before a commit or before a test build goes to the owner - it checks that the bytes, the defaults, the docs and the evidence still agree. Not for finding new addresses (sh4-re) and not for running the game (sh4-runtime-test).
---

# Review pass

This project's failure mode is a plausible change with a stale address. The review checks the
contracts that are cheap to check and expensive to discover in a playthrough.

Read first: the item in `docs/plans/items/`, `docs/re/BINARY-MAP.md`, `data/sites.json`, and the
definition of done (`docs/plans/01-definition-of-done.md`).

## Checklist

**Bytes**

- Every address the change uses is in `docs/re/BINARY-MAP.md` with evidence, or the change adds it.
- `data/sites.json` and `python tools\verify-sites.py` still agree; a changed site re-verifies with
  `--search`.
- No hand-copied bytes in `src/`: the table is generated from `data/sites.json`.
- A `verify-failed` result skips the site and logs it; it never writes anyway.

**Behaviour**

- New behaviour is off by default, and one ini key changes exactly one thing.
- The simulation stays at 30 Hz unless the item says otherwise; a presentation change cannot alter
  gameplay state.
- Nothing writes to the exe, the saves, `dxcfg.ini` or `goginput.ini`.
- The chain to the original `d3d8` module is intact when our DLL is present (OTSMod still opens).

**Evidence**

- The claim in the commit is backed by a validation file with numbers, or is labelled untested.
- A run that contradicts an earlier one is explained, not ignored.
- `docs/re/OPEN-QUESTIONS.md` reflects what the change answered and what it opened.

**Repo**

- `powershell -File tools\check-repo.ps1` passes.
- Skills are in sync (`sync-agent-skills.ps1 -Check` prints "in sync").
- No game file, build output, log or machine path is tracked.
- Commit is one item, Conventional Commits, and the message says how it was verified.

## Output

Most severe first. For each finding: file and line, what is wrong, what would make it right. End
with a verdict — `ready`, `ready for a test build but not for enable-by-default`, or `not ready` —
and name the one thing that most likely breaks in game.

## Done when

* Every checklist section is answered, including "not applicable" with a reason.
* The verdict names the risk, not a score.
* Anything that needs the game is handed to `sh4-runtime-test` with the observation to look for.

## Delegating this pass

Spawn a subagent with: "You are the reviewer for sh4-60fps. Load the `sh4-review` skill, then review
<change/commit/branch> against `docs/plans/01-definition-of-done.md` and the item file. Run
`python tools\verify-sites.py` and `tools\check-repo.ps1`. Report findings most severe first with
file:line, then a verdict and the risk to watch in game. Do not edit repository files and do not
commit."
