/* [keys] quicksave + [dev] quicksave_slot: a development save anywhere.
 *
 * Runs the save screen's own slot writer 0x56F370(0, step, slot) to the end
 * on the game thread, from the Present hook (between two frames, after the
 * tick and the draw). That writer builds the save buffer (0x4FC0E0, the
 * player block included), the header (0x4FC300) and writes both to
 * save\sh4.sav (0x408960). The save-count bump of the save screen
 * (0x56F5F0) is skipped. Only in free play: game state 6, no menu, no
 * look-at, no interaction, player state < 100, no event lock. Observed:
 * docs/validation/10-quicksave-2026-12-01.md. */
#include <windows.h>
#include <stdint.h>

#include "ini.h"
#include "log.h"
#include "quicksave.h"

#define VA_STATE0 0x01236D4Cu   /* game state: 6 = in game */
#define VA_MENU 0x0107BF54u     /* in-game menu state: 0 = playing */
#define VA_MENU_REQ 0x0107BF58u /* requested menu */
#define VA_LOOKAT 0x010834C0u   /* camera look-at running */
#define VA_ILOCK 0x010835D8u    /* interaction input lock */
#define VA_PSTATE 0x010A1134u   /* player state (+0x214) */
#define VA_EVLOCK 0x00FD5BB0u   /* event lock read by the input gate 0x52E0B0 */
#define VA_WORLD 0x00FD5A90u
#define VA_SCENE 0x00FD5A94u
#define VA_GAME_HWND 0x006E7D90u
#define SAVE_SLOT_WRITER 0x0056F370u
#define SAVE_SLOTS 30

typedef int(__cdecl *SaveWriterFn)(int unused, int step, int slot);

static int g_slot;  /* 1-based, 0 = off */
static int g_was_down;

void quicksave_configure(int slot_1based)
{
    g_slot = (slot_1based >= 1 && slot_1based <= SAVE_SLOTS) ? slot_1based : 0;
    if (g_slot != 0 && sh4_hotkey(SH4_KEY_QUICKSAVE) != 0) {
        log_line(0, "quicksave: key 0x%02X writes save slot %d (dev; free play only)",
                 sh4_hotkey(SH4_KEY_QUICKSAVE), g_slot);
    } else if (sh4_hotkey(SH4_KEY_QUICKSAVE) != 0) {
        log_warn("quicksave: [keys] quicksave is set but [dev] quicksave_slot is not 1..%d; off",
                 SAVE_SLOTS);
    }
}

int quicksave_enabled(void)
{
    return g_slot != 0 && sh4_hotkey(SH4_KEY_QUICKSAVE) != 0;
}

static int32_t rd(uint32_t va)
{
    return *(volatile int32_t *)(uintptr_t)va;
}

static const char *blocked_reason(void)
{
    if (rd(VA_STATE0) != 6) {
        return "not in game";
    }
    if (rd(VA_MENU) != 0 || rd(VA_MENU_REQ) != 0) {
        return "a menu is open";
    }
    if (rd(VA_LOOKAT) != 0) {
        return "the camera is turned by the game";
    }
    if (rd(VA_ILOCK) != 0) {
        return "an interaction is running";
    }
    if (rd(VA_PSTATE) >= 100 || rd(VA_EVLOCK) != 0) {
        return "an event or cutscene is running";
    }
    return NULL;
}

static int game_has_focus(void)
{
    HWND game = *(HWND volatile *)(uintptr_t)VA_GAME_HWND;
    return game != NULL && GetForegroundWindow() == game;
}

void quicksave_on_frame(void)
{
    int down;
    const char *why;
    int result = -99;
    int calls = 0;
    if (!quicksave_enabled()) {
        return;
    }
    down = sh4_hotkey_down(SH4_KEY_QUICKSAVE);
    if (!down || g_was_down || !game_has_focus()) {
        g_was_down = down;
        return;
    }
    g_was_down = down;
    why = blocked_reason();
    if (why != NULL) {
        log_line(0, "quicksave: not now (%s)", why);
        MessageBeep(MB_ICONHAND);
        return;
    }
    __try {
        SaveWriterFn write = (SaveWriterFn)(uintptr_t)SAVE_SLOT_WRITER;
        result = write(0, 0, g_slot - 1);
        ++calls;
        while (result == 1 && calls < 8) {
            result = write(0, 1, g_slot - 1);
            ++calls;
        }
    } __except (1) {
        log_warn("quicksave: the save writer faulted after %d call(s)", calls);
        MessageBeep(MB_ICONHAND);
        return;
    }
    if (result == 0) {
        log_line(0, "quicksave: slot %d written (world %d scene %d, %d calls)", g_slot,
                 rd(VA_WORLD), rd(VA_SCENE), calls);
        MessageBeep(MB_OK);
    } else {
        log_warn("quicksave: slot %d not written (result %d after %d calls)", g_slot, result, calls);
        MessageBeep(MB_ICONHAND);
    }
}
