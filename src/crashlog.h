#ifndef SH4_CRASHLOG_H
#define SH4_CRASHLOG_H

/* [debug] crash_log: a vectored exception handler that writes one block to
 * sh4_60fps.log when an access violation (or another fatal exception) happens
 * in the game's own code: the address, the registers, the bytes there and the
 * return addresses into the exe found on the stack. It never handles the
 * exception: the game crashes exactly as before. At most a few blocks per run.
 * Off unless the key is set; observe only. */
void crashlog_start(int enabled);
void crashlog_stop(void);

#endif
