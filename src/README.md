# Source layout

Built by `build.bat` (item 02). The shipping target is `build\sh4_60fps.dll`; the installer puts it
in the game folder as `d3d8.dll` and renames the previous occupant to `d3d8_upstream.dll`.

```
src/
  d3d8.def        exports of the proxy; decorated __stdcall aliases, not guessed names
  sites.h         GENERATED from data/sites.json by tools/gen-sites.py - do not edit
  sh4.h           version and file names shared by the modules
  paths.{c,h}     DLL directory and path joining
  log.{c,h}       timestamped file log, line-flushed, one mutex, OutputDebugString for warnings
  ini.{c,h}       sh4_60fps.ini reader; unknown keys are logged, defaults from docs/architecture/DLL.md
  hash.{c,h}      SHA-256 of a file through CNG (bcrypt.dll)
  chain.{c,h}     upstream selection and lazy LoadLibrary; never a bare "d3d8.dll"
  patch.{c,h}     verify-before-write, VirtualProtect, per-site/group result, restore
  clock.{c,h}     one-shot post-init probe: period 0x610DDC, QPF, fps global, frame counter
  d3d8_api.h      D3D8 vtable indices and thunk typedefs for the telemetry hooks
  telemetry.{c,h} per-frame CSV/meta, device vtable host, F11 MARK, chunked flush
  osd.{c,h}       [osd] rate: rate-key message, 5x7 font quads drawn from the Present hook
  crashlog.{c,h}  [debug] crash_log: address, registers and stack return addresses of a crash in the exe
  interp.{c,h}    item 07 prototype: 60 presents with every other update skipped
  proxy.c         Direct3DCreate8, ValidateVertexShader, ValidatePixelShader, DebugSetMute
  enginefix.c     DllMain: log, hashes, ini, knob mapping, verify, telemetry start
  version.rc      VERSIONINFO 0.2.0.0 (must match CHANGELOG.md)
  probe/          throwaway plugin ABI probe (build.bat probe), the Q13 evidence
```

Rules that the layout encodes:

* `sites.h` is generated and ignored by git. A hand-edited byte in `src/` is a review failure.
* Nothing in `src/` writes to a file inside the game folder except the DLL's own ini and log.
* The proxy never replaces the original `d3d8` module; it loads it by full path and forwards.
* The proxy target uses the static CRT. The probe is deliberately `/MD`, because the plugin ABI
  passes a `std::vector<std::string>` by value and must use the framework's CRT ABI.
* No machine path is in the source: `build.bat` reads `[build].vcvars` from `config.local.toml`.
