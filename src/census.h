#pragma once

#include "ini.h"

#include <wchar.h>

/* D3D8 call census (item 07, record/replay feasibility). Off unless
 * [telemetry] census = 1. It observes only: every device call is counted per
 * presented frame and forwarded unchanged; nothing in the exe is patched.
 *
 * The device hook host (telemetry.c) calls census_install when it copies the
 * device vtable, and the begin-scene/present hooks at each frame boundary. */

void census_configure(const Sh4Config *config);
int census_enabled(void);

/* Where the summary JSON goes: <dir>\census-<stamp>.json. */
void census_set_output(const wchar_t *dir, const wchar_t *stamp);

/* Replace every slot of the copied device vtable except Present and
 * BeginScene (owned by telemetry.c) with a counting forwarder. `original` is
 * the device's own vtable. */
void census_install(void **device_vtable, void *const *original);

void census_on_begin_scene(void);
void census_on_present(int game_state);
void census_shutdown(void);
