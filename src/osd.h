#pragma once

/* [osd] rate and [osd] quicksave: a short on-screen line for the rate key and
 * the developer quick save key (docs/architecture/DLL.md, "On-screen message"). Drawn by the Present hook in telemetry.c just before
 * the game's frame is presented, inside its own BeginScene/EndScene and a
 * state block, so the game's render state is untouched. */

/* rate = [osd] rate, quicksave = [osd] quicksave; each is off when its key is missing. */
void osd_configure(int rate, int quicksave);
/* 1 when either message is on: the Present hook must be wrapped. */
int osd_enabled(void);
/* Keeps the device's own (unwrapped) methods; called when the device is wrapped. */
void osd_install(void **original_vtable);
/* Shows `text` (ASCII) for about 2 s. `warn` = 1 draws it in amber. Any thread.
 * osd_show is the rate key's message ([osd] rate), osd_show_quicksave the
 * quick save key's ([osd] quicksave); each does nothing while its key is off. */
void osd_show(const char *text, int warn);
void osd_show_quicksave(const char *text, int warn);
/* Called on the render thread right before Present. */
void osd_draw(void *device);
