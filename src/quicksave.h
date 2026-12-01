#ifndef SH4_QUICKSAVE_H
#define SH4_QUICKSAVE_H

/* [dev] quicksave_slot (1..30, 0 = off) with [keys] quicksave. */
void quicksave_configure(int slot_1based);
int quicksave_enabled(void);
/* Called from the Present hook on the game thread. */
void quicksave_on_frame(void);

#endif
