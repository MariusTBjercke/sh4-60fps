#pragma once

#include "sites.h"

/* [debug] site_hits (observe only): how often the game reaches each patch site
 * that hands control to the DLL, split by the rate at the time.
 *
 * Every site whose bound patched bytes lead into the DLL's code (the rel32 of a
 * redirected CALL or JMP, or a callback address the game pushes) is pointed at
 * a small thunk of its own instead: pushfd, a locked increment of the site's
 * counter for the current rate, popfd, then a jump to the DLL function it was
 * bound to. Registers, flags and the stack are as the function expects them.
 * Float operands and plain immediates are data reads and cannot be counted.
 * Sites that F7 puts back to their stock bytes at 30 Hz are not reached at
 * 30 Hz. */

/* After patch_bind_operands and before patch_apply. `rate` = the start rate. */
void site_hits_bind(Sh4Site *sites, int count, int rate);
/* Every rate switch (F7, menus). */
void site_hits_rate(int rate);
/* Counts per key and per site to the log; `why` names the moment ("exit", "report"). */
void site_hits_dump(const char *why);
