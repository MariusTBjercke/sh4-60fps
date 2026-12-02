#pragma once

/* [osd] rate: a short on-screen line for the rate key (docs/architecture/DLL.md,
 * "On-screen message"). Drawn by the Present hook in telemetry.c just before
 * the game's frame is presented, inside its own BeginScene/EndScene and a
 * state block, so the game's render state is untouched. */

/* enabled = [osd] rate; off when the key is missing. */
void osd_configure(int enabled);
int osd_enabled(void);
/* Keeps the device's own (unwrapped) methods; called when the device is wrapped. */
void osd_install(void **original_vtable);
/* Shows `text` (ASCII) for about 2 s. `warn` = 1 draws it in amber. Any thread. */
void osd_show(const char *text, int warn);
/* Called on the render thread right before Present. */
void osd_draw(void *device);
