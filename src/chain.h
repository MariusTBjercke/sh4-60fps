#pragma once

#include <windows.h>

/* Upstream resolution (docs/architecture/DLL.md):
 *   d3d8_upstream.dll -> d3d8_framework.dll -> ori_d3d8.dll -> system d3d8.dll.
 *
 * chain_init() only selects and hashes the winner: it must not load a DLL from
 * DllMain. The module is loaded lazily on the first exported call, which is
 * outside the loader lock. */

int chain_init(const wchar_t *dir);
FARPROC chain_proc(const char *name);
