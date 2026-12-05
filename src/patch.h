#pragma once

#include "sites.h"

typedef struct Sh4PatchSummary {
    int total;
    int verified;
    int verify_failed;
    int applied;
    int disabled;
    int blocked;
    int write_failed;
} Sh4PatchSummary;

/* Verify every site against live memory (VA = image base + rva) and write the
 * patched bytes only for sites whose enabled flag is set. A group (the sites of
 * one knob) is written only when every site in it verifies; a mismatch skips
 * that site and blocks the rest of its group, and the log says which. */
void patch_apply(Sh4Site *sites, int count, Sh4PatchSummary *summary);

/* Sites with a DLL operand get the address of a DLL-owned constant as their
 * patched bytes. The constants are computed for the tick rate `rate` (the
 * stock value scaled by 30 / rate), so 60, 75 or 120 Hz need no new site.
 * Call before patch_apply; the original bytes are still verified first. */
/* [input] mouse_look sensitivity, percent of 1/360 rad per count (x, y). */
void patch_set_mouse_look(int percent_x, int percent_y);
/* [input] pan_key: virtual-key code (0 = off), pan_invert_x/y (1 = flip that
 * axis; 0 = the view follows the mouse) and pan_range_x/y in degrees. The pan
 * speed is the mouse_look sensitivity. */
/* [debug] cam: per-tick third-person camera log while panning. */
void patch_set_debug_cam(int on);
void patch_set_mouse_pan(int vkey, int invert_x, int invert_y, int range_x_deg, int range_y_deg);
void patch_bind_operands(Sh4Site *sites, int count, int rate);

/* The ini-style name of a knob ("tick_haunting"), for logs. */
const char *patch_knob_name(int knob);

/* Best effort: put back the original bytes of every site this process patched. */
void patch_restore(void);

/* Rewrite one site that patch_apply verified: patched = 1 writes its patched
 * bytes, 0 its original bytes. The live bytes must be one of the two, or the
 * site is left alone and 0 is returned. */
int patch_set(const Sh4Site *site, int patched);

/* A rate switch (F7, [tick] menus): DLL values that must follow the current
 * rate without re-patching ([tick] scene_speed). */
void patch_rate_changed(int rate);

/* The rate of the game outside the menus, for the play time ([tick] play_time). */
void patch_set_play_rate(int rate);
