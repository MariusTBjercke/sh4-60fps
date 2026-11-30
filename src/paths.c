#include "paths.h"

#include <stdio.h>
#include <wchar.h>

int sh4_module_dir(HMODULE module, wchar_t out[MAX_PATH])
{
    DWORD length = GetModuleFileNameW(module, out, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        out[0] = L'\0';
        return 0;
    }

    wchar_t *slash = wcsrchr(out, L'\\');
    if (slash == NULL) {
        out[0] = L'\0';
        return 0;
    }
    *slash = L'\0';
    return 1;
}

int sh4_path_join(wchar_t out[MAX_PATH], const wchar_t *dir, const wchar_t *name)
{
    if (_snwprintf_s(out, MAX_PATH, _TRUNCATE, L"%s\\%s", dir, name) < 0) {
        out[0] = L'\0';
        return 0;
    }
    return 1;
}
