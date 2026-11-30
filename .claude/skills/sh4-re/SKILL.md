---
name: sh4-re
description: Use when Silent Hill 4 needs something proven from inside SILENT HILL 4.exe - a function, global, vtable slot, struct offset, patch site, or an explanation of why a game behaviour happens. Not for testing a build in the running game (sh4-runtime-test) or for checking community claims (sh4-research).
---

# Reverse engineering pass

Every patch rests on bytes someone proved. This role finds them, proves them against the file, and
leaves them where the next session does not have to search again.

Read first: `AGENTS.md` ("Verified facts" and "Ghidra recipe"), `docs/re/BINARY-MAP.md`,
`docs/re/TIME-BASE.md`, `docs/re/OPEN-QUESTIONS.md`. Do not repeat them here.

## Method

1. **Check what is known.** Search `docs/re/BINARY-MAP.md`, `data/sites.json` and the item files
   before opening Ghidra. Most questions already have a partial answer.
2. **Write down what would settle it** before searching: an address with a caller, a writer and a
   reader, a vtable slot with its arguments. If you cannot name the evidence, the question is not
   ready.
3. **Find an anchor**, strongest first: an imported function's callers (`QueryPerformanceCounter`,
   `timeGetTime`, `Direct3DCreate8`), a global with a known writer (use `get_xrefs_to` and separate
   writers from readers), a float or string literal, a vtable slot, or a function already in the
   map. A `get_function_xrefs` hit is a call; a data-array entry is **not** an xref.
4. **Read the assembly for immediates.** On this 32-bit x86 build the decompiler hides arguments of
   helper calls (it prints `__alldiv()` with none at `0x414EF9`) and mislabels data. Absolute
   addresses are literals, so a `MOV [0x5D5248], 0x1E` is the truth about a global write.
5. **Check the call site before believing the callee.** A function that looks like a timer may be an
   `ftol` helper (`FUN_00575E30`), and a data table may hold function pointers (`0x611964`).
6. **Prove the bytes.** Anything that becomes a patch site gets a row in `data/sites.json` with
   RVA, original bytes, patched bytes and a masked signature, and must pass
   `python tools\verify-sites.py --search`.
7. **Record it.** Address, kind, what it does, the instruction or xref that proves it, confidence.
   `docs/re/BINARY-MAP.md` for facts, `docs/re/OPEN-QUESTIONS.md` for what is still open.
8. **Say what is unproven.** "Reads this way" is not "seen in game". Hand runtime questions to
   `sh4-runtime-test` with the log line that would show it.

## Traps seen in this binary

* Function pointers stored in data arrays (entity updates, the state table at `0x611964`) do not
  appear as xrefs; create functions at the targets and follow the struct.
* A shared float in `.rdata` (`0x5B7E80`) can have dozens of readers and still be one patch site —
  but it can also serve non-time uses. Sample before declaring.
* The engine is full of x87 `float10`; a value that looks like `double` in the decompiler may be an
  extended-precision intermediate.
* `thiscall` functions take `this` in `ECX`; the decompiler shows it as `param_1` only when it is
  used. Check the call site for the real argument count.
* Fixed image base `0x400000`, no ASLR: absolute addresses in the binary are absolute in memory.
  Still write them as RVA in `data/sites.json` and compute the VA.

## Done when

* The claim has an address, the instruction or xref behind it, and the build hash it holds on.
* `data/sites.json` verifies if a site changed; `docs/re/BINARY-MAP.md` has the row; the open
  question is answered, narrowed or explicitly still open.
* What needs the running game is named, with the observation that would confirm it.

## Delegating this pass

Spawn a subagent with: "You are the reverse engineer for sh4-60fps. Load the `sh4-re` skill, then
<question>. Read `docs/re/BINARY-MAP.md` first so you do not re-derive known addresses. Report the
address, the calling convention and arguments or the offset, the bytes that prove it, and what
remains unproven. Do not edit repository files and do not commit. Naming functions in the Ghidra
project is fine."
