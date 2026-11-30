---
name: sh4-research
description: Use when checking prior art or community claims about Silent Hill 4 frame rates, comparing game builds, or deciding what to measure next; also for finding how other old engines solved interpolation. Not for reading this exe (sh4-re) or running the game (sh4-runtime-test).
---

# Research pass

The project is small and other people have tried the same thing. Knowing exactly what they claimed,
on which build, saves a week — but a claim from a forum is not a fact, and an address from another
build is a trap.

Read first: `docs/re/PRIOR-ART.md`, `docs/re/OPEN-QUESTIONS.md`, `docs/plans/00-context.md`, and the
"Verified facts" block in `AGENTS.md`.

## Method

1. **State the question as a decision.** "Is Nemesis' 60 fps mod worth studying?" is a decision;
   "research 60 fps mods" is not. The answer must change what we do next.
2. **Record source, date, build and claim verbatim** in `docs/re/PRIOR-ART.md`. A quote without a
   date is not reusable.
3. **Separate three things:** what the source observed, what they implemented, and what they say
   the cause is. The first is data, the second is a lead, the third is a hypothesis.
4. **Never import addresses.** Compare the *idea* with our own map. If a source names an address,
   check whether our `docs/re/BINARY-MAP.md` has the equivalent and say so.
5. **Look for the missing half.** The public attempts describe symptoms ("can't move in attack
   stance", "final boss unbeatable", "sound slightly late"). Those are clues to which subsystem is
   tick-counted; turn each into a question in `docs/re/OPEN-QUESTIONS.md` or a check in
   `docs/testing/INGAME-PROTOCOL.md`.
6. **Borrow technique, not code.** Interpolation on fixed-step engines is a solved pattern
   (previous/current transform, alpha, camera first). Cite the pattern, not an implementation.
7. **Propose the measurement.** A research result ends with "measure X, expect Y", not with a
   summary.

## Where to look

* PCGamingWiki and its file pages, for what is fixed and what is known broken.
* GitHub issues/releases of mods for this game and for other fixed-step PC ports.
* GOG forums and the Silent Hill community archives, for version differences.
* PS2 cheat codes for 60 fps, if any, as a hint about which loops are frame-denominated.

## Done when

* `docs/re/PRIOR-ART.md` has the row with URL, date, claim and what it means for us.
* The decision the question was asked for is made, or the missing evidence is named.
* Any new runtime question is in `docs/re/OPEN-QUESTIONS.md`, not only in the reply.

## Delegating this pass

Spawn a subagent with: "You are the researcher for sh4-60fps. Load the `sh4-research` skill, then
<question>. Read `docs/re/PRIOR-ART.md` and `docs/re/OPEN-QUESTIONS.md` first. Report each source
with URL, date, verbatim claim and what it changes for us; separate observation from hypothesis.
Do not edit repository files and do not commit."
