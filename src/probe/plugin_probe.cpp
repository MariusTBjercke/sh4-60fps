/*
 * sh4-60fps plugin ABI probe - throwaway, not a shipping artifact.
 *
 * Exports the four symbols sh4modloader's "SH4Framework" looks for in
 * plugins\*.dll (docs/re/INSTALLED-STACK.md, docs/re/OPEN-QUESTIONS.md Q13)
 * and writes one timestamped line per call to plugin_probe.log next to this
 * DLL. It answers, in one game launch:
 *
 *   1. does the framework load a plugin and call LoadPlugin? with which int?
 *   2. is Update called per frame, and on which thread?
 *   3. is UnloadPlugin called on a normal exit?
 *   4. what does ExecuteCommand receive?
 *
 * Build with `build.bat probe` (deliberately /MD: the plugin ABI passes a
 * std::vector<std::string> by value, so the CRT must match the framework's
 * dynamic MSVCP140 ABI - see docs/architecture/DLL.md).
 */

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <string>
#include <vector>

static HMODULE g_self;
static FILE* g_log;
static CRITICAL_SECTION g_log_lock;
static DWORD g_attach_thread;
static unsigned long g_update_calls;

static void probe_dir(wchar_t* out, DWORD count)
{
    DWORD len = GetModuleFileNameW(g_self, out, count);
    if (len == 0 || len >= count) {
        out[0] = L'\0';
        return;
    }
    while (len > 0 && out[len - 1] != L'\\') {
        --len;
    }
    out[len > 0 ? len - 1 : 0] = L'\0';
}

static void probe_log(const char* fmt, ...)
{
    if (g_log == NULL) {
        return;
    }

    SYSTEMTIME now;
    GetLocalTime(&now);

    EnterCriticalSection(&g_log_lock);
    fprintf(g_log, "%04u-%02u-%02u %02u:%02u:%02u.%03u [%lu] ",
            now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond,
            now.wMilliseconds, GetCurrentThreadId());
    va_list args;
    va_start(args, fmt);
    vfprintf(g_log, fmt, args);
    va_end(args);
    fputc('\n', g_log);
    fflush(g_log);
    LeaveCriticalSection(&g_log_lock);
}

static void probe_open_log(void)
{
    if (g_log != NULL) {
        return;
    }

    wchar_t dir[MAX_PATH];
    wchar_t path[MAX_PATH];
    probe_dir(dir, MAX_PATH);
    if (dir[0] == L'\0') {
        return;
    }
    _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\plugin_probe.log", dir);
    if (_wfopen_s(&g_log, path, L"a") != 0) {
        g_log = NULL;
    }
    if (g_log != NULL) {
        probe_log("probe: log opened pid=%lu", GetCurrentProcessId());
    }
}

extern "C" BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = instance;
        g_attach_thread = GetCurrentThreadId();
        DisableThreadLibraryCalls(instance);
        InitializeCriticalSection(&g_log_lock);
        probe_open_log();
        probe_log("probe: DllMain PROCESS_ATTACH tid=%lu", g_attach_thread);
    } else if (reason == DLL_PROCESS_DETACH) {
        probe_log("probe: DllMain PROCESS_DETACH tid=%lu", GetCurrentThreadId());
        if (g_log != NULL) {
            fclose(g_log);
            g_log = NULL;
        }
        DeleteCriticalSection(&g_log_lock);
    }
    return TRUE;
}

/*
 * C++ linkage and the same signatures as plugins\OTSMod.dll, so both the plain
 * names and the decorated names the framework may use are exported (the .def
 * adds the plain aliases).
 */
__declspec(dllexport) int __stdcall LoadPlugin(int argument);
__declspec(dllexport) int __stdcall UnloadPlugin(void);
__declspec(dllexport) int __stdcall Update(void);
__declspec(dllexport) int __stdcall ExecuteCommand(std::vector<std::string> arguments);

int __stdcall LoadPlugin(int argument)
{
    probe_open_log();
    probe_log("probe: LoadPlugin(arg=%d) tid=%lu attach_tid=%lu",
              argument, GetCurrentThreadId(), g_attach_thread);
    return 1;
}

int __stdcall UnloadPlugin(void)
{
    probe_log("probe: UnloadPlugin() tid=%lu update_calls=%lu",
              GetCurrentThreadId(), g_update_calls);
    return 1;
}

int __stdcall Update(void)
{
    const unsigned long call = ++g_update_calls;
    /* First three calls prove per-frame vs one-shot; then one per ~10 s at 30 Hz. */
    if (call <= 3 || (call % 300) == 0) {
        probe_log("probe: Update() call=%lu tid=%lu", call, GetCurrentThreadId());
    }
    return 1;
}

int __stdcall ExecuteCommand(std::vector<std::string> arguments)
{
    probe_log("probe: ExecuteCommand(count=%u) tid=%lu",
              static_cast<unsigned>(arguments.size()), GetCurrentThreadId());
    for (size_t i = 0; i < arguments.size(); ++i) {
        probe_log("probe:   arg[%u]=\"%s\"", static_cast<unsigned>(i), arguments[i].c_str());
    }
    return 1;
}
