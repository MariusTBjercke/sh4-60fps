#pragma once

#include <windows.h>

/* Bug report key ([keys] report): while the key is set, a thread samples a few
 * game and player values about every 2 ms (observe only). Pressing the key in
 * the game writes sh4_60fps_report_<date>_<time>.txt next to the DLL: the
 * values now, one line per second and every change of the main values over
 * the last 60 s, then the log so far. Off unless the key is set. */
void report_start(const wchar_t *dir);
void report_stop(void);
