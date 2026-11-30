#pragma once

/* One-shot clock probe: waits until the main loop has stored its frame period,
 * then logs what the engine is actually using. This is the item-03 evidence for
 * "the knob moved the clock"; per-frame telemetry is item 04.
 *
 * Start it only when a site was enabled; stop it from DllMain detach so the
 * thread cannot outlive the log. */
void clock_probe_start(int expected_fps);
void clock_probe_stop(void);
