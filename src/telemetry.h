#pragma once

#include "ini.h"
#include "patch.h"

/* Per-frame telemetry (item 04). Off unless [telemetry] csv = 1; with it off
 * nothing is wrapped and the DLL behaves exactly like 0.3.0.
 *
 * Configure in DllMain after the patch pass (before the game can call
 * Direct3DCreate8), wrap the IDirect3D8 while forwarding it, and flush from
 * DLL_PROCESS_DETACH. */
void telemetry_configure(const Sh4Config *config, const wchar_t *dll_dir,
                         const char *exe_sha256, const char *dll_sha256,
                         const Sh4PatchSummary *summary);
void telemetry_wrap_d3d8(void *d3d8);
void telemetry_shutdown(void);
int telemetry_enabled(void);
