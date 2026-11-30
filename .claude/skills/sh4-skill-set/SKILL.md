---
name: sh4-skill-set
description: Use when the same kind of sh4-60fps work happens a second time and you are deciding whether it belongs in a project skill, an AGENTS.md rule, docs/re/, or a user-level skill; also when creating, changing, merging or deleting anything under .agents/skills, .claude/skills or .claude/agents.
---

# Growing and pruning the project skill set

The general method is the user-level `project-skill-set` skill; read it when available. This file
adds what is specific to sh4-60fps.

## Where knowledge goes

| It is... | Goes to |
|---|---|
| a proven address, instruction or offset | `docs/re/BINARY-MAP.md` |
| how the time base works, or why a strategy was chosen | `docs/re/TIME-BASE.md`, `docs/plans/00-context.md` |
| a patch site (RVA + bytes + signature) | `data/sites.json`, verified by `tools/verify-sites.py` |
| an external claim | `docs/re/PRIOR-ART.md` with URL and date |
| a rule a later edit must not break | `AGENTS.md` ("Rules") and, if it is a repeated check, `sh4-review` |
| a measurement from a run | `docs/validation/` |
| a machine path or local tool | `config.local.toml` or `local/` |
| a repeating procedure for this repo | a project skill |

Two-strike rule: the second time the same kind of work happens, it becomes a skill or a check —
not the first.

## Two trees, kept identical

1. Edit only `.agents/skills/<name>/SKILL.md`.
2. Run `powershell -ExecutionPolicy Bypass -File tools\sync-agent-skills.ps1`; `-Check` exits 1 on
   drift.
3. Add or update the row in `AGENTS.md` ("Specialist passes").
4. End every skill with a delegation prompt.

## The current set, and what it is not for

| Skill | Not for |
|---|---|
| `sh4-re` | running the game, checking community claims |
| `sh4-research` | reading this exe, installing a build |
| `sh4-runtime-test` | finding addresses, reviewing code |
| `sh4-review` | finding new addresses, writing tests |
| `sh4-skill-set` | doing any of the above |

If two descriptions start matching the same request, merge them or move the shared text into
`AGENTS.md`.

## Cap and pruning

Six or seven skills total. Delete a skill when its rule became a script or a check, moved into
`AGENTS.md`, or stopped being true — and say so in the commit.

## Delegating this pass

Spawn a subagent with: "You are the skill-set reviewer for sh4-60fps. Load the `sh4-skill-set` skill,
read `.agents/skills`, `.claude/agents` and `AGENTS.md`, and run
`tools\sync-agent-skills.ps1 -Check`. Report skills that restate facts, overlap, lack a trigger
sentence, are missing from `AGENTS.md`, or differ between the trees. Do not edit repository files
and do not commit."
