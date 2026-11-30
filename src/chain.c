#include "chain.h"

#include "hash.h"
#include "log.h"
#include "paths.h"

#include <stdio.h>
#include <string.h>

static wchar_t g_path[MAX_PATH];
static char g_sha256[65];
static unsigned long long g_size;
static int g_selected;
static HMODULE g_module;
static INIT_ONCE g_once = INIT_ONCE_STATIC_INIT;

static int file_exists(const wchar_t *path)
{
    DWORD attributes = GetFileAttributesW(path);
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

static int select_candidate(const wchar_t *path)
{
    if (!file_exists(path)) {
        return 0;
    }
    _snwprintf_s(g_path, MAX_PATH, _TRUNCATE, L"%s", path);
    return 1;
}

int chain_init(const wchar_t *dir)
{
    static const wchar_t *local_names[] = {
        L"d3d8_upstream.dll",
        L"d3d8_framework.dll",
        L"ori_d3d8.dll",
    };
    wchar_t candidate[MAX_PATH];
    wchar_t system_dir[MAX_PATH];
    UINT system_length;

    g_selected = 0;
    g_path[0] = L'\0';
    g_sha256[0] = '\0';
    g_size = 0;

    for (int i = 0; i < (int)(sizeof(local_names) / sizeof(local_names[0])); ++i) {
        if (!sh4_path_join(candidate, dir, local_names[i])) {
            continue;
        }
        if (select_candidate(candidate)) {
            g_selected = 1;
            break;
        }
    }

    if (!g_selected) {
        system_length = GetSystemDirectoryW(system_dir, MAX_PATH);
        if (system_length > 0 && system_length < MAX_PATH &&
            sh4_path_join(candidate, system_dir, L"d3d8.dll") && select_candidate(candidate)) {
            g_selected = 1;
        }
    }

    if (!g_selected) {
        log_warn("chain: no upstream d3d8 found (tried d3d8_upstream.dll, d3d8_framework.dll, "
                 "ori_d3d8.dll, system); Direct3DCreate8 will return null");
        return 0;
    }

    if (!sh4_file_info(g_path, &g_size, g_sha256)) {
        log_warn("chain: cannot hash upstream %ls", g_path);
        _snprintf_s(g_sha256, sizeof(g_sha256), _TRUNCATE, "unavailable");
    }
    log_line(0, "chain: upstream %ls size=%llu sha256=%s", g_path, g_size, g_sha256);
    return 1;
}

static BOOL CALLBACK load_once(PINIT_ONCE once, PVOID parameter, PVOID *context)
{
    (void)once;
    (void)parameter;
    (void)context;

    if (g_selected) {
        g_module = LoadLibraryW(g_path);
        if (g_module == NULL) {
            log_warn("chain: LoadLibrary failed for %ls (error %lu)", g_path, GetLastError());
        } else {
            log_line(1, "chain: loaded upstream %ls", g_path);
        }
    }
    return TRUE;
}

static HMODULE chain_module(void)
{
    InitOnceExecuteOnce(&g_once, load_once, NULL, NULL);
    return g_module;
}

FARPROC chain_proc(const char *name)
{
    HMODULE module = chain_module();
    if (module == NULL) {
        return NULL;
    }

    FARPROC proc = GetProcAddress(module, name);
    if (proc == NULL) {
        log_warn("chain: upstream %ls does not export %s", g_path, name);
    }
    return proc;
}
