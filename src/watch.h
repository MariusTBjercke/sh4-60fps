#pragma once

#include <stdint.h>

/* Diagnostic watch (item 09): F6 arms hardware breakpoints in the game's main
 * thread: data write breakpoints on up to two addresses ([debug] watch1/2)
 * and execute breakpoints on up to two functions ([debug] exec1/2). Every 5 s
 * it logs which instructions wrote the addresses, or who called the functions
 * with which first two arguments, and the first code addresses on the stack.
 * Off unless a key is set; observe only. */
void watch_start(uint32_t address1, uint32_t address2, uint32_t exec1, uint32_t exec2);
void watch_stop(void);
