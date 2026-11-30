# Installed module stack

The game folder already contains a mod stack, and any new DLL has to fit around it. This is the
verified map — `tools/inspect-modules.py` for the imports and exports, plus a string scan of
`d3d8.dll` — taken 2026-11-25. Sizes and hashes are the ones in this install; a reinstall can change
them.

## What is there

| File | Size | Identity (evidence) | Role |
|---|---|---|---|
| `d3d8.dll` | 41 472 | exports `Direct3DCreate8`, `ValidateVertexShader`, `ValidatePixelShader`, `DebugSetMute`; strings `SH4Framework :: Loaded`, `Initializing plugins...`, `/plugins`, `ori_d3d8.dll`, `LoadPlugin`, `UnloadPlugin` | **sh4modloader's proxy ("SH4Framework")** — it owns the `d3d8.dll` name |
| `ori_d3d8.dll` | 1 441 792 | v1.0.0.6361 "GOG.com DirectX 8 wrapper"; imports `d3d9.dll` | GOG's D3D8-on-D3D9 wrapper, loaded **by name** by the framework |
| `dinput8.dll` | 608 256 | v1.0.0.8538, exports `DirectInput8Create` + `XInput*` | GOG's input wrapper, driven by `goginput.ini` |
| `plugins/OTSMod.dll` | 78 336 | exports `?LoadPlugin@@YGHH@Z`, `?UnloadPlugin@@YGHX@Z`, `?Update@@YGHX@Z`, `ExecuteCommand`, `CSH4Plugin` ctor | the one installed plugin (Zealot's camera mod) |
| `checkdx.dll` | 40 960 | exports `CreateD3D`, `CreateDI`, `GetDSDeviceID`; imports `d3d8.dll`, `DINPUT8.dll`, `DSOUND.dll` | the game's own probe, used by the config/check tools. **Not a mod** |
| `CheckSpec.dll` | 53 248 | exports `CheckCPU`, `CheckDirectX`, `CheckMemory`, … | the game's own check tool |
| `dshow.dll` | 11 308 032 | exports `CoCreateGuid`, `CoInitialize`, `CoTaskMemAlloc`, …; imports `DDRAW.dll`, `bcrypt.dll` | unexplained — do not touch |
| `backup_mods/`, `backup_og/` | — | `backup_og/d3d8.dll` has the same hash as `ori_d3d8.dll` | the install history: GOG's `d3d8.dll` was renamed, the framework took its name |

## The chain

```
SILENT HILL 4.exe
  └─ d3d8.dll                  SH4Framework (sh4modloader)
       ├─ ori_d3d8.dll         GOG wrapper  ->  d3d9.dll
       └─ plugins\*.dll        LoadPlugin / Update / UnloadPlugin / ExecuteCommand
            └─ OTSMod.dll      camera mod
```

The framework resolves `ori_d3d8.dll` **dynamically by name** (it is not in its import table; the
name is a string in the DLL). That is why renaming the GOG wrapper would break the install, and why
a new proxy can sit in front without touching the wrapper.

## Confirmed at runtime (2026-11-25)

With the item-02 proxy installed (`d3d8.dll` = ours, the framework renamed to `d3d8_upstream.dll`),
the running 32-bit process had this set:

```
d3d8.dll            ours, sha256 b028fd23…
d3d8_upstream.dll   SH4Framework, sha256 2fe5570b…
ori_d3d8.dll        GOG wrapper, sha256 4343428b…
d3d9.dll            system
OTSMod.dll          plugin, still loaded
MSVCP140.dll        dynamic CRT used by the framework
```

The exe import table names `d3d8.dll` and `Direct3DCreate8` is its only d3d8 import; with the proxy
in front, the call still reached the wrapper and the title screen rendered.

Full hashes of this install (the abbreviated ones in the table above are the same files):

| File | sha256 |
|---|---|
| `d3d8.dll` (SH4Framework) | `2fe5570b2089b3d47089e26a8196c2fcdea05b1d2cdad8d70243b2168a1aae62` |
| `ori_d3d8.dll` (GOG wrapper) | `4343428b4977a6145525ba12053c7b6188df2efbdc1c8e8136205d3a593be8fe` |
| `plugins\OTSMod.dll` | `83e0690be054fecb13802216f9f1f057f38e1eb2d201a77f7c81693a4ba7c280` |

Plugin ABI, from the probe (Q13): `LoadPlugin(int)` is called once with `0x400000` (the game image
base), `Update()` is called per frame on the game's main thread, and `UnloadPlugin()` is **not**
called on a normal exit. The framework resolves the plain export names, so a plugin needs no
`CSH4Plugin` export. With the proxy installed, the owner confirmed that the OTSMod F1 overlay still
opens (2026-11-25).

## What this means for our DLL

Two routes, in order of how cheaply they can be disproved:

**Route A — plugin loaded by the framework.** `plugins/OTSMod.dll` shows the ABI the framework
expects: `int __stdcall LoadPlugin(int)`, `int __stdcall UnloadPlugin(void)`,
`int __stdcall Update(void)`, `int __stdcall ExecuteCommand(std::vector<std::string>)`, and a
`CSH4Plugin` class. A stub DLL in `plugins\` with those exports would tell us in one launch whether
the framework loads us and whether `Update` is called per frame. It did: see "Confirmed at runtime"
above. `Update` is per frame on the main thread, `LoadPlugin`'s `int` is the exe image base, and
`UnloadPlugin` is not called on exit. What is still unknown: the exact semantics of
`ExecuteCommand`'s argument (no command was sent), and whether a plugin can install inline hooks (it
should — it is ordinary in-process code).

**Route B — proxy in the `d3d8.dll` slot.** Ours becomes `d3d8.dll`, the framework is renamed (for
example `d3d8_framework.dll`), and we forward to it; it keeps finding `ori_d3d8.dll` by name. This
is the route the design in `docs/architecture/DLL.md` assumes, because presentation work needs the
D3D8 device. It is more invasive on disk but predictable.

Decide between them with the stub experiment in item `02`; do not build the whole proxy before the
stub has answered whether Route A works.

## Install scenarios

What the mod's installer has to handle, and what it must not guess. Hashes are from this install;
`tools/inspect-modules.py --json` produces them for any machine.

| What is in the slot | Detected by | Installer does |
|---|---|---|
| Clean GOG install | `d3d8.dll` = sha256 `4343428b4977…` (GOG wrapper), no `ori_d3d8.dll` | renames it to `d3d8_upstream.dll`, installs ours as `d3d8.dll` |
| sh4modloader installed | `d3d8.dll` = sha256 `2fe5570b2089…` (SH4Framework), `ori_d3d8.dll` present | renames the framework to `d3d8_upstream.dll`, installs ours; the framework still finds `ori_d3d8.dll` by name |
| This mod installed | `d3d8.dll` matches our own hash | upgrade in place, keep the manifest |
| Unknown DLL | neither hash, no manifest | **refuse** and list the hash; `-Force` only after a backup |

The mod itself has no dependency on sh4modloader: on a clean install it is the only proxy and chains
straight to the GOG wrapper (or the system `d3d8.dll`). The plugin build exists for people who
already run the framework and for development — not because the mod needs it.

Install order: **sh4modloader first, then this mod.** The framework's installer renames whatever is
in the `d3d8.dll` slot to `ori_d3d8.dll`; running it after us produces a confusing chain even when
it happens to keep working.

## Rules

* Never rename or replace `ori_d3d8.dll`; the framework loads it by name.
* Never ship a `d3d8.dll` that does not forward to whatever was there before.
* `checkdx.dll`, `CheckSpec.dll`, `dshow.dll` are not ours. Leave them alone.
* Record the hashes of everything in the folder before an install script runs, and compare after
  uninstall (`tools/inspect-modules.py --json` gives them).
