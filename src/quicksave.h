#ifndef SH4_QUICKSAVE_H
#define SH4_QUICKSAVE_H

#include <wchar.h>

/* [dev] quicksave_slot (1..30, 0 = off) with [keys] quicksave; label =
 * [dev] quicksave_label; menu = [dev] quicksave_menu (the key opens the save
 * screen; Shift + key writes the slot); dll_dir holds sh4_60fps_quicksave.txt. */
void quicksave_configure(int slot_1based, int label, int menu, const wchar_t *dll_dir);
/* [dev] quickload with [keys] quickload: a load list in free play. */
void quickload_configure(int mode); /* 1 = through the title, 2 = directly */
/* Target of the dev-quickload-confirm site (data/sites.json). */
void quickload_confirm_thunk(void);
/* Target of the dev-quicksave-label site (data/sites.json). */
void quicksave_label_thunk(void);
int quicksave_enabled(void);
/* Called from the Present hook on the game thread. */
void quicksave_on_frame(void);

#endif
