# Multi-agent RE workflow

Reverse engineering is the slow part of this project and the part where a subagent pays for itself:
Ghidra output is large, repetitive and mostly irrelevant to the main conversation. This is how to
fan it out without losing discipline.

The rule that makes it work: **subagents read and report, the main agent verifies and writes.**

## Why fan out at all

The questions in `docs/re/OPEN-QUESTIONS.md` are independent — the camera path, the node matrices
and the skinning upload can be found in parallel because they touch different code. A single agent
that decompiles all three fills its context with pseudocode it will not need again.

The second win is the *census* task: `0x5B7E80` has ≈ 66 readers and needs a temporal audit, and
`FUN_0055AE60` has ≥ 260 call sites. That is a list, not a conversation; a subagent can return a
table and the main agent keeps one screen of it.

## Pattern 1 — one question, one read-only analyst

Delegate one open question per subagent, with:

* the question and the evidence that would settle it (from `OPEN-QUESTIONS.md`),
* the addresses already known (so it does not re-derive them),
* the exact Ghidra tools available, and the instruction to use them directly,
* the report shape: claim, address, bytes/xref that prove it, confidence, what is unproven,
* "do not edit files, do not commit".

Three of these run well in parallel and produce material for items `06`–`08`.

## Pattern 2 — batch triage with a fixed output schema

For a list of N call sites, ask for a table with one row per site and a verdict:

```
address | function | what it multiplies by | time-related? | notes
```

Then the main agent samples 5 rows against the real bytes before trusting the table. A schema makes
the output checkable; a prose report does not.

## Pattern 3 — adversarial second pass

For a claim the implementation will depend on (the camera upload slot, the node offset), run a
second subagent that is told only the claim and asked to **refute** it from the binary. Two
independent sightings of the same instruction is the cheapest confidence this project can buy.

## Verification (non-negotiable)

1. Every address a subagent reports is re-checked in the main session: `get_function_by_address`,
   `decompile_function`, or `read_memory` at the VA.
2. A claim that cannot be re-checked stays out of `docs/re/BINARY-MAP.md`. It can live in the item
   notes as "unverified".
3. Subagents never write to `data/sites.json`, `docs/`, or the game. One writer, one file.
4. If two subagents disagree, the bytes decide — not the more confident report.

## Cost control

* Ask for the answer, not the exploration: "report the upload instruction", not "analyse the
  renderer".
* Paste the addresses, do not make the child search the whole binary for a concept.
* Limit each child to one question; a child that returns two answers usually did neither well.
* Keep raw Ghidra output in the child's context. The main session should receive a table of five
  rows, not five decompilations.

## Ready-made delegations for the next session

```
You are the reverse engineer for sh4-60fps. Load the sh4-re skill, then answer Q1 from
docs/re/OPEN-QUESTIONS.md: where is the camera view matrix built and uploaded to D3D8? Use the
Ghidra MCP tools on /SH4/SILENT HILL 4.exe. Known anchors: main loop 0x414A50, entity updater
0x553850, fps/dt 0x55AE50/0x55AE60. Report the function, the globals/offsets, the instruction that
uploads the matrix, the confidence, and what is unproven. Do not edit files or commit.
```

```
You are the reverse engineer for sh4-60fps. Load the sh4-re skill, then answer Q2 and Q3 from
docs/re/OPEN-QUESTIONS.md: where are per-node world matrices composed, and how is skinning
uploaded? Start from 0x553850 and the 0x53xxxx model module. Report offsets, the compose function
and the upload slot, with the bytes that prove each. Do not edit files or commit.
```

```
You are the reverse engineer for sh4-60fps. Load the sh4-re skill. Produce a table of every reader
of the 1/30 float at 0x5B7E80 (about 66): address, function, what the constant is used for, and
whether it is time. Flag the non-time uses. Do not edit files or commit.
```
