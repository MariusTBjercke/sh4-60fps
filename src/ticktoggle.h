#pragma once

#include "sites.h"

/* Strategy A in-game A/B (item 09): the rate key (F7, [keys] rate_toggle) switches the simulation between the
 * configured 60 Hz state and the stock 30 Hz state while the game runs. Only
 * started when strategy A is active (present_fps = 60, fps_global = 60). */
/* menus = 1 ([tick] menus): the simulation runs at the stock 30 Hz while the
 * game is in a menu (title, load/save or options, or any in-game menu;
 * docs/validation/09-menus-2026-11-29.md) and returns to the F7 choice
 * when it leaves. */
void tick_toggle_start(const Sh4Site *sites, int count, int menus, int scene_lock);
void tick_toggle_stop(void);
/* For the bug report: 0 when the switch is not running; otherwise 1, the F7
 * choice (1 = 60 Hz) and whether a menu holds the stock 30 Hz. */
int tick_toggle_status(int *user_fast, int *in_menu);
