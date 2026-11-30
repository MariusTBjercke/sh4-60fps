#pragma once

#include <windows.h>

/* One line-flushed log file next to the DLL, one mutex, optional
 * OutputDebugString for warnings (docs/architecture/DLL.md, "Logging").
 *
 * Levels: 0 = summary, 1 = one line per site, 2 = per frame. */

int log_open(const wchar_t *dir);
void log_close(void);
void log_set_level(int level);

void log_line(int level, const char *fmt, ...);
void log_warn(const char *fmt, ...);
