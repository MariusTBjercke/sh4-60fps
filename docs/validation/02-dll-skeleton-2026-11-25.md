# Item 02 — d3d8 proxy skeleton and plugin ABI probe — 2026-11-25

Build: DLL 0.2.0 (`build\sh4_60fps.dll`, sha256 `b028fd231729bd32067622539ad15382c958e939b580348275e3216e386a2756`,
148 992 bytes; `/Brepro`, two consecutive clean builds hashed identically), exe sha256
`1f846769ebc68f953bbe29936f9475b6f9facdef19abdeb404cf71c358f26833`
Config: `sh4_60fps.ini` installed from `dist-files\`, with only `[core] log = 1` changed from the
template; `[core] enabled = 0`, `[time] present_fps = 30`, `match_dt = 0`
Baseline: this is the first run; the stock image before installation is recorded in the install
manifest snapshot (21 files)

Plan item: `docs/plans/items/02-dll-skeleton.md`
Screenshots and raw captures: `local/run-2026-11-25/` (not committed)

## What was run

1. `python tools\verify-sites.py` → `4/4 sites ok` on the installed exe.
2. Step 0, plugin ABI probe: `cmd /c build.bat probe`, copy `build\sh4_60fps_probe.dll` to
   `<game>\plugins\`, start the game, let it run ~20 s, close it with `WM_CLOSE`, read
   `plugins\plugin_probe.log`, then remove the probe. One launch, 2026-11-25 16:23.
3. Proxy: `cmd /c build.bat`, then `powershell -File tools\install.ps1`. The installer recognised
   the occupant as SH4Framework (`2fe5570b…`), renamed it to `d3d8_upstream.dll` and installed the
   proxy as `d3d8.dll`.
4. Start the game from `<game>\SILENT HILL 4.exe`, wait for the title screen, close it with
   `WM_CLOSE`. Several launches were used to capture the log, the module list and the title screen;
   the save file was hashed before and after and did not change.
5. Module list of the running 32-bit process (from 32-bit PowerShell, because a 64-bit
   `Process.Modules` sees only the WOW64 layer).
6. `powershell -File tools\uninstall.ps1` → restored the framework and compared the module stack
   against the install snapshot; then installed the same build again for the owner's F1 check.

## Step 0: plugin ABI (answers Q13)

Probe log, verbatim (`<game>\plugins\plugin_probe.log`):

```
2026-11-25 16:23:33.001 [27168] probe: DllMain PROCESS_ATTACH tid=27168
2026-11-25 16:23:33.001 [27168] probe: LoadPlugin(arg=4194304) tid=27168 attach_tid=27168
2026-11-25 16:23:34.305 [27168] probe: Update() call=1 tid=27168
2026-11-25 16:23:34.311 [27168] probe: Update() call=2 tid=27168
2026-11-25 16:23:34.345 [27168] probe: Update() call=3 tid=27168
2026-11-25 16:23:44.240 [27168] probe: Update() call=300 tid=27168
2026-11-25 16:23:53.902 [27168] probe: DllMain PROCESS_DETACH tid=27168
```

* The framework loads a plugin and calls `LoadPlugin(int)` once.
* `4194304` is `0x00400000`, the game's fixed image base: the argument is the exe base, not a flag.
* `Update()` is called per frame: call 300 at 10.9 s after call 1, i.e. ~30 Hz, matching the game.
* `DllMain`, `LoadPlugin` and `Update` all run on thread 27168 — the game's main thread.
* `UnloadPlugin()` was **not** called on a normal `WM_CLOSE` exit (the process detached normally:
  `DllMain PROCESS_DETACH` ran).
* `ExecuteCommand` was not called without a command; its export is the decorated
  `?ExecuteCommand@@YGHV?$vector@…@@@Z`, the ABI documented in `docs/re/INSTALLED-STACK.md`.

Conclusion: the plugin route is viable as a development entry point (per-frame, main thread), and
the proxy remains the shipping artifact as decided. Q13 is answered in `docs/re/OPEN-QUESTIONS.md`.

## Proxy log (final build, verbatim with the path redacted)

```
2026-11-25 16:38:24.818 [29612] sh4-60fps 0.2.0 loaded
2026-11-25 16:38:24.818 [29612] dll: <game>\d3d8.dll size=148992 sha256=b028fd231729bd32067622539ad15382c958e939b580348275e3216e386a2756
2026-11-25 16:38:24.820 [29612] build: SILENT HILL 4.exe size=2793472 sha256=1f846769ebc68f953bbe29936f9475b6f9facdef19abdeb404cf71c358f26833 match=yes
2026-11-25 16:38:24.820 [29612] chain: upstream <game>\d3d8_upstream.dll size=41472 sha256=2fe5570b2089b3d47089e26a8196c2fcdea05b1d2cdad8d70243b2168a1aae62
2026-11-25 16:38:24.820 [29612] ini: sh4_60fps.ini
2026-11-25 16:38:24.820 [29612] ini: core.enabled=0 core.log=1
2026-11-25 16:38:24.820 [29612] ini: time.present_fps=30 time.match_dt=0 time.experimental=0
2026-11-25 16:38:24.820 [29612] ini: interp.camera=0 interp.actors=0 telemetry.csv=0 telemetry.flush_frames=600
2026-11-25 16:38:24.820 [29612] core: enabled=0, verify and log only
2026-11-25 16:38:24.820 [29612] image base 0x00400000 (data/sites.json assumes 0x00400000)
2026-11-25 16:38:24.820 [29612] site sched-period-divisor   ok    VA 0x00414EFB  1E (disabled)
2026-11-25 16:38:24.820 [29612] site fps-global-init        ok    VA 0x0040316F  1E 00 00 00 (disabled)
2026-11-25 16:38:24.820 [29612] site dt-const-rdata         ok    VA 0x005B7E80  89 88 08 3D (disabled)
2026-11-25 16:38:24.820 [29612] site dt-const-inline        ok    VA 0x004116BB  89 88 08 3D (disabled)
2026-11-25 16:38:24.820 [29612] sites: 4/4 verified, 4 disabled
2026-11-25 16:38:24.820 [29612] patches: 0 applied, 4 disabled
2026-11-25 16:38:24.829 [29612] chain: loaded upstream <game>\d3d8_upstream.dll
2026-11-25 16:38:24.829 [29612] proxy: Direct3DCreate8(0x000000DC) -> upstream
2026-11-25 16:38:39.629 [29612] process exit
```

`Direct3DCreate8(0xDC)` is the game asking for Direct3D 8.0 (220); the call reached the upstream
through the full path, so the chain is exercised, not just resolved.

## Module list of the running process

```
module count: 96
DINPUT8.dll       <game>\DINPUT8.dll
d3d8.dll          <game>\d3d8.dll              <- ours, sha256 b028fd23…
dshow.dll         <game>\dshow.dll
d3d8_upstream.dll <game>\d3d8_upstream.dll     <- SH4Framework, sha256 2fe5570b…
MSVCP140.dll      C:\Windows\System32\MSVCP140.dll
ori_d3d8.dll      <game>\ori_d3d8.dll          <- GOG wrapper, sha256 4343428b…
d3d9.dll          C:\Windows\System32\d3d9.dll
OTSMod.dll        <game>\plugins\OTSMod.dll    <- plugin still loaded
dinput8.dll       C:\Windows\System32\dinput8.dll
```

The title screen was reached with this stack (`local/run-2026-11-25/run7-final-title.png`). OTSMod.dll
being loaded proves the framework's plugin enumeration still ran with the proxy in front of it.

## Owner check

The owner started the installed build and pressed F1, and reported: "Ja, den lastet inn fint med F1"
— the OTSMod overlay opened with the proxy in front. That closes the last acceptance item of
`docs/plans/items/02-dll-skeleton.md`.

## Install / uninstall

```
install: SH4Framework (sh4modloader) -> d3d8_upstream.dll
install: d3d8.dll sha256 b028fd231729bd32067622539ad15382c958e939b580348275e3216e386a2756 (0.2.0.0)
install: manifest <game>\sh4_60fps.install.json

uninstall: d3d8.dll restored from d3d8_upstream.dll (sha256 2fe5570b2089b3d47089e26a8196c2fcdea05b1d2cdad8d70243b2168a1aae62)
uninstall: module stack matches the pre-install snapshot (21 files)
```

The uninstall snapshot covers every top-level `.dll`, `.exe`, `.ini` and `plugins\**\*.dll`: 21
files, all matching the hashes taken before the first install after the uninstall. The exe hash was
unchanged at every step. The save file (`<game>\save\sh4.sav`, sha256 `5e8cbe61…`) was copied to
`local\` before the first launch and its hash was identical afterwards.

## Interpretation

* The proxy loads in the `d3d8` slot, resolves the framework by full path, hashes it and forwards
  `Direct3DCreate8`; the game renders and reaches the title screen.
* All four sites verify against live memory on the installed exe; nothing is written with
  `[core] enabled = 0`, and the summary says exactly that.
* The installed stack is unchanged below us; OTSMod is still loaded and its F1 overlay opens
  (owner check above).
* The installer's ownership boundary holds: it changed only `d3d8.dll`, `d3d8_upstream.dll`,
  `sh4_60fps.ini` and its manifest, and uninstall put the 21-file module stack back exactly.

## Still open

* `UnloadPlugin` is not called on a normal exit; plugin builds must not rely on it (Q13).
* `ExecuteCommand`'s argument semantics are still unobserved; no command was sent.
* `dshow.dll` is loaded and is imported directly by the exe; the premise in Q14 ("something loads it
  by name") was wrong, and what it wraps is still unexplained.
