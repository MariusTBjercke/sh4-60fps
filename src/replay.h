#pragma once

#include "d3d8_api.h"
#include "ini.h"

#include <stdint.h>

/* Item 07 replay v0/v1: present every game frame twice. The game keeps its stock
 * 30 Hz loop; the device calls of each frame (from the previous Present to
 * this one) are recorded, and after the game's own Present they are replayed
 * and presented again half a game period later. v0 replays the frame exactly:
 * 60 presents, 30 distinct images, no black frames. Off unless
 * [interp] replay = 1.
 *
 * The device hook host (telemetry.c) configures the module, chains its hooks
 * on top of the copied device vtable, and calls replay_after_present from its
 * Present hook. */

typedef struct ReplayPresent {
    unsigned long long before;   /* QPC just before the extra Present */
    unsigned long long after;    /* QPC just after it */
    uint32_t replay_us;          /* time spent replaying the recorded calls */
} ReplayPresent;

void replay_configure(const Sh4Config *config);
int replay_enabled(void);

/* `device_vtable` is the copied vtable the device will use; the hooks chain to
 * whatever it holds (census or telemetry hooks). `original` is the device's
 * own vtable: the replay calls it directly so nothing above sees replayed
 * calls. */
void replay_install(void *device, void **device_vtable, void *const *original);

/* Called just before the game's Present is forwarded: device calls made by
 * the layers below during Present are then forwarded without being recorded.
 * With [interp] blend = 1 (v1) it first redraws the frame with the
 * vertex-shader constants of ticks N-1 and N blended halfway, so the game's
 * Present shows the in-between image. Returns the alpha of the image the
 * game's Present will show: 0.5 for a blend, 0 for the live frame. */
float replay_before_present(void *device);

/* Called once per game Present, after it returned `game_result`.
 * `present_start` is the QPC taken just before the game's Present call.
 * Returns 1 and fills `out` when the extra Present ran. */
int replay_after_present(void *device, HRESULT game_result, unsigned long long present_start,
                         Sh4PresentFn present, ReplayPresent *out);

void replay_shutdown(void);
