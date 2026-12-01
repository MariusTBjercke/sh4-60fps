# Conventions

## Language

* Repository: English, in code, comments, docs and commit messages.
* Chat with the owner: Norwegian, unless the work is itself in English.

## Commits

Conventional Commits. One plan item = one commit; a fix discovered inside an item is its own commit
with a `fix` type.

```
feat(dll): load as a d3d8 proxy and log verified sites
feat(patches): add the four time-base knobs behind ini keys
docs(re): record the scheduler deadline arithmetic
fix(hooks): chain Direct3DCreate8 to the original module
chore(plan): mark item 02 done
```

Types: `feat`, `fix`, `docs`, `chore`, `refactor`, `test`, `perf`.
Scopes: `dll`, `patches`, `hooks`, `interp`, `tools`, `re`, `plan`, `docs`.

A commit that changes behaviour says what the new behaviour is and how it was verified, or names
the validation file. "Works" is not a verification.

## Branches

`main` is the working branch for this project: it is a research effort with one developer, so
feature branches only for changes that will take more than one session. Name them
`<type>/<item-id>-<slug>`, for example `feat/02-dll-skeleton`.

## Commands

Run from the repository root:

```powershell
python tools\verify-sites.py
powershell -ExecutionPolicy Bypass -File tools\check-repo.ps1
powershell -ExecutionPolicy Bypass -File tools\sync-agent-skills.ps1
```

`check-repo.ps1` must pass before a commit that touches `data/`, `tools/` or the skills.

## Files and data

* Nothing from the game is committed: no exe, no `data\*.bin`, no saves, no logs from a play session.
* `data/sites.json` is the only place a patch site is defined; code is generated from it.
* Machine paths live in `config.local.toml` (git-ignored) and are referenced by key, not inlined.
* Raw captures live in `local/` and are never committed; the analysis goes to `docs/validation/`.

## Versions and releases

Semantic versions, starting at 0.1.0 (the first public release; earlier numbers were unreleased
development builds). The version lives in `CHANGELOG.md` (`## [x.y.z] - date`), `SH4_VERSION` in
`src/sh4.h` and `src/version.rc`; they must match. Development builds between releases keep the
next version number; bump it once per release, not per build.

Nothing is released until the owner has played the build. A release:

1. `powershell -ExecutionPolicy Bypass -File tools\check-repo.ps1` passes and
   `python tools\verify-sites.py` is all ok on the installed build.
2. `powershell -ExecutionPolicy Bypass -File tools\package-release.ps1` builds
   `dist\sh4-60fps-<version>.zip` (it refuses when the versions disagree).
3. Commit, tag `v<version>`, push, and `gh release create v<version> <zip>` with the install and
   uninstall steps, what was tested, and the zip's SHA-256.

The zip extracts into the game folder. `sh4_60fps_install.bat` keeps the original `d3d8.dll` as
`d3d8_upstream.dll`; nobody edits the folder by hand.

## Agent work

* Subagents report findings; the main agent edits and commits.
* A claim about the binary needs an address; a claim about behaviour needs a validation file.
* Do not re-derive what `docs/re/BINARY-MAP.md` already records; extend it.
