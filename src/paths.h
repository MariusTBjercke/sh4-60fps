#pragma once

#include <windows.h>

/* Directory of the DLL that was loaded (the game folder in practice). */
int sh4_module_dir(HMODULE module, wchar_t out[MAX_PATH]);

/* dir + "\" + name. Returns 0 on truncation. */
int sh4_path_join(wchar_t out[MAX_PATH], const wchar_t *dir, const wchar_t *name);
