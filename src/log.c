#include "log.h"

#include "paths.h"
#include "sh4.h"

#include <share.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static FILE *g_file;
static CRITICAL_SECTION g_lock;
static int g_lock_ready;
static int g_level;

static void log_write(const char *text)
{
    if (!g_lock_ready) {
        return;
    }

    EnterCriticalSection(&g_lock);
    if (g_file != NULL) {
        SYSTEMTIME now;
        GetLocalTime(&now);
        fprintf(g_file, "%04u-%02u-%02u %02u:%02u:%02u.%03u [%lu] %s\n",
                now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond,
                now.wMilliseconds, GetCurrentThreadId(), text);
        fflush(g_file);
    }
    LeaveCriticalSection(&g_lock);
}

int log_open(const wchar_t *dir)
{
    wchar_t path[MAX_PATH];

    if (!g_lock_ready) {
        InitializeCriticalSection(&g_lock);
        g_lock_ready = 1;
    }

    if (!sh4_path_join(path, dir, SH4_LOG_NAME)) {
        return 0;
    }
    /* Others may read it while the game runs (Notepad, the bug report key). */
    g_file = _wfsopen(path, L"w", _SH_DENYWR);
    if (g_file == NULL) {
        return 0;
    }
    return 1;
}

void log_close(void)
{
    if (!g_lock_ready) {
        return;
    }
    EnterCriticalSection(&g_lock);
    if (g_file != NULL) {
        fclose(g_file);
        g_file = NULL;
    }
    LeaveCriticalSection(&g_lock);
}

void log_set_level(int level)
{
    if (level < 0) {
        level = 0;
    }
    if (level > 2) {
        level = 2;
    }
    g_level = level;
}

void log_line(int level, const char *fmt, ...)
{
    char message[1024];
    va_list args;

    if (level > g_level) {
        return;
    }

    va_start(args, fmt);
    _vsnprintf_s(message, sizeof(message), _TRUNCATE, fmt, args);
    va_end(args);
    log_write(message);
}

void log_warn(const char *fmt, ...)
{
    char message[1024];
    va_list args;

    va_start(args, fmt);
    _vsnprintf_s(message, sizeof(message), _TRUNCATE, fmt, args);
    va_end(args);

    char line[1100];
    _snprintf_s(line, sizeof(line), _TRUNCATE, "WARN %s", message);
    log_write(line);
    OutputDebugStringA("sh4-60fps: ");
    OutputDebugStringA(line);
    OutputDebugStringA("\n");
}
