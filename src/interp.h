#pragma once

#include "ini.h"

/* Item 07 prototype: present at 60 Hz while the simulation updates at 30 Hz.
 * The device hook host (telemetry.c) calls interp_on_present once per Present. */

void interp_configure(const Sh4Config *config);
void interp_on_begin_scene(void);
void interp_on_present(void);
void interp_shutdown(void);
