#pragma once

/* [debug] dialogue = 1: observe-only subtitle/message probe (item 09, dialogue
 * at 60 Hz; docs/re/DIALOGUE.md). A thread polls the message globals every
 * 2 ms and logs each new line, each clear and each re-arm with the wall time,
 * the tick, the armed seconds and how much of the previous line was left.
 * Nothing in the game is written. */
void dlg_probe_start(void);
void dlg_probe_stop(void);

/* [debug] trace1..trace4: log each change of up to four dwords (0 = unused). */
void trace_start(const unsigned *addresses);
void trace_stop(void);

/* [debug] entities = 1: once a second, log every entity slot whose draw object
 * moved, with its update callback, position and speed per second and per tick
 * (observe only). For finding per-tick movers such as the street outside the
 * window; compare a 60 Hz and an F7 30 Hz stretch. */
void entity_probe_start(void);
void entity_probe_stop(void);
