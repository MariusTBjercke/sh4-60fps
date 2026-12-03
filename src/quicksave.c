/* [keys] quicksave + [dev] quicksave_slot: a development save anywhere.
 *
 * Runs the save screen's own slot writer 0x56F370(0, step, slot) to the end
 * on the game thread, from the Present hook (between two frames, after the
 * tick and the draw). That writer builds the save buffer (0x4FC0E0, the
 * player block included), the header (0x4FC300) and writes both to
 * save\sh4.sav (0x408960). The save-count bump of the save screen
 * (0x56F5F0) is skipped. Only in free play: game state 6, no menu, no
 * look-at, no interaction, player state < 100, no event lock. Observed:
 * docs/validation/10-quicksave-2026-12-01.md. With [osd] quicksave the
 * outcome is also shown on screen for ~2 s (osd.c).
 *
 * [dev] quicksave_label: the save/load slot list (0x56FF20) names a row by a
 * place label (message label + 0x12D, CALL 0x50B580 at 0x5700C5), which for
 * a save made away from a save point is often the wrong place. The key
 * records the written slot's play time and the local time in
 * sh4_60fps_quicksave.txt next to the DLL; the site dev-quicksave-label sends
 * that call to quicksave_label_thunk, which writes "Quick save HH:MM" on the
 * row whose slot and play time still match (a later normal save into the slot
 * gets its place name back). Nothing is written to the save file.
 *
 * The text is handed to the drawer 0x559E70 as a ready glyph buffer in the
 * proportional font the place names use: glyph codes below 0xE0 are that
 * font (index 0xE0 - code, width from the font table, 0x557660), codes from
 * 0xE0 up are fixed-width cells. The ASCII parser 0x5560F0 gives plain text
 * the fixed-width codes (c + 0x13B for letters, 0x555CD0) and only gives
 * 0x100 - c after a "\h" (space = 0), which is how the row number and the
 * play time are written; building the buffer here also allows a lowercase
 * 'e', which the parser reads as an end code (CMP AL,0x65 at 0x556164). */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ini.h"
#include "log.h"
#include "osd.h"
#include "paths.h"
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
#define VA_CARD_DIR 0x0107C1A0u     /* card 0 directory; slot headers at +0x20, 0x30 each */
#define SLOT_HEADER_USED 7          /* header +0x00 of a written slot */
#define VA_LABEL_DRAW 0x0050B580u   /* (0, message, x, y): the call the label site replaces */
#define VA_TEXT_DRAW 0x00559E70u    /* (glyph buffer, x, y); 0x50B580 = this on a message */
#define VA_TEXT_RESET 0x005573D0u   /* (0): what 0x50B580 calls after the draw */
#define GLYPH_END 0xFFFFu           /* end of a glyph buffer, followed by 0x8000 */

/* [dev] quicksave_menu: what the red notebook does (docs/architecture/TICK-HUNT.md,
 * phase 6). Its start event 0x4CCF80 runs the setup 0x4CCD60 (clears the
 * block 0x00FD14F8..0x00FD1577, sets up the fade sprite, makes a helper
 * entity 0x00FD1578 in category 0x40); its per-tick handler 0x4CCFE0 then
 * calls 0x4141A0 (0x00ECB210 = 0), opens the in-game menu in mode 1
 * (0x4F8DD0 through the thunk 0x4D0C60) and hands it the save callback
 * 0x4CCDC0 (0x4F8E40 through 0x4D0C80). The callback runs the save screen
 * (0x571AC0/0x571B10, 0x570760), closes the menu (0x4F8E60), frees the helper
 * entity and sets 0x00FD1577; the handler then clears 0x00FD1570 and calls
 * 0x4141B0 (0x00ECB210 = 1). Here the key does the first half between two
 * ticks and the frame hook does the second half once 0x00FD1577 is set. */
#define FN_NOTEBOOK_SETUP 0x004CCD60u
#define FN_PAUSE_OFF 0x004141A0u     /* 0x00ECB210 = 0 */
#define FN_PAUSE_ON 0x004141B0u      /* 0x00ECB210 = 1 */
#define FN_MENU_OPEN 0x004F8DD0u     /* returns 1 when the menu request was made */
#define FN_MENU_CALLBACK 0x004F8E40u /* (callback): stored while a menu is active */
#define FN_SAVE_CALLBACK 0x004CCDC0u
#define VA_MENU_ALLOWED 0x0107BF50u  /* 0x4F8DD0 opens nothing while 0 */
#define VA_NB_FADE 0x00FD1570u       /* float fade level of the save screen */
#define VA_NB_DONE 0x00FD1577u       /* byte: the callback has finished */
#define VA_NB_HELPER 0x00FD1578u     /* helper entity slot (freed by the callback) */
#define FN_SLOT_FREE 0x00553AA0u     /* (slot): what the callback uses to free it */

typedef void(__cdecl *VoidFn)(void);
typedef int(__cdecl *IntFn)(void);
typedef int(__cdecl *SetCallbackFn)(uint32_t callback);

static const struct {
    uint32_t va;
    uint8_t bytes[8];
} g_menu_code[] = {
    {FN_NOTEBOOK_SETUP, {0x57, 0x33, 0xC0, 0xB9, 0x20, 0x00, 0x00, 0x00}},
    {FN_PAUSE_OFF, {0xC7, 0x05, 0x10, 0xB2, 0xEC, 0x00, 0x00, 0x00}},
    {FN_PAUSE_ON, {0xC7, 0x05, 0x10, 0xB2, 0xEC, 0x00, 0x01, 0x00}},
    {FN_MENU_OPEN, {0xA1, 0x50, 0xBF, 0x07, 0x01, 0x85, 0xC0, 0x74}},
    {FN_MENU_CALLBACK, {0xA1, 0x54, 0xBF, 0x07, 0x01, 0x85, 0xC0, 0x74}},
    {FN_SAVE_CALLBACK, {0x0F, 0xB6, 0x05, 0x75, 0x15, 0xFD, 0x00, 0x53}},
    {FN_SLOT_FREE, {0x57, 0x8B, 0x7C, 0x24, 0x08, 0x85, 0xFF, 0x74}},
};
typedef void(__cdecl *SlotFreeFn)(void *slot);

static int g_menu;        /* [dev] quicksave_menu, after the code check */
static int g_menu_open;   /* 1 from the key until the callback reports done */
static DWORD g_menu_since;

typedef int(__cdecl *SaveWriterFn)(int unused, int step, int slot);
typedef void(__cdecl *TextDrawFn)(const uint16_t *glyphs, int x, int y);
typedef void(__cdecl *TextResetFn)(int value);

#define SAVE_WORK_SIZE 0x5A30u      /* what 0x4FBD10 allocates for 0x0107CD68 */
static void *volatile *const g_work_ptr = (void *volatile *)(uintptr_t)0x0107CD68u;
static __declspec(align(16)) uint8_t g_work[SAVE_WORK_SIZE];

static int g_slot;  /* 1-based, 0 = off */
static int g_was_down;
static int g_label;               /* [dev] quicksave_label */
static wchar_t g_label_path[MAX_PATH];
static int g_label_slot;          /* 1-based slot of the last quick save, 0 = none recorded */
static uint32_t g_label_playtime; /* that slot's header +0x04 when it was written */
static char g_label_text[32];
static uint16_t g_label_glyphs[34]; /* g_label_text in the proportional font, kept for the run */

/* ASCII -> proportional-font glyph codes, as 0x5560F0 does after "\h". */
static void label_glyphs(void)
{
    int n = 0;
    for (const char *c = g_label_text; *c != '\0' && n < (int)_countof(g_label_glyphs) - 2; ++c) {
        unsigned char u = (unsigned char)*c;
        if (u == ' ') {
            g_label_glyphs[n++] = 0;
        } else if (u > ' ' && u < 0x7F) {
            g_label_glyphs[n++] = (uint16_t)(0x100u - u);
        }
    }
    g_label_glyphs[n++] = GLYPH_END;
    g_label_glyphs[n] = 0x8000u;
}

static void label_load(void)
{
    FILE *file = NULL;
    int slot = 0;
    unsigned int playtime = 0;
    char clock[8] = {0};
    if (_wfopen_s(&file, g_label_path, L"r") != 0 || file == NULL) {
        return;
    }
    if (fscanf_s(file, "%d %x %7s", &slot, &playtime, clock, (unsigned)sizeof(clock)) == 3 &&
        slot >= 1 && slot <= SAVE_SLOTS) {
        g_label_slot = slot;
        g_label_playtime = playtime;
        _snprintf_s(g_label_text, sizeof(g_label_text), _TRUNCATE, "Quick save %s", clock);
        label_glyphs();
    }
    fclose(file);
}

static void label_record(int slot)
{
    const uint8_t *header = (const uint8_t *)(uintptr_t)(VA_CARD_DIR + 0x20u + (uint32_t)(slot - 1) * 0x30u);
    SYSTEMTIME now;
    FILE *file = NULL;
    char clock[8];
    if (!g_label || g_label_path[0] == L'\0') {
        return;
    }
    if (*(const volatile int16_t *)header != SLOT_HEADER_USED) {
        log_warn("quicksave: slot %d header not marked used after the write; no list label", slot);
        return;
    }
    GetLocalTime(&now);
    _snprintf_s(clock, sizeof(clock), _TRUNCATE, "%02u:%02u", (unsigned)now.wHour,
                (unsigned)now.wMinute);
    g_label_slot = slot;
    g_label_playtime = *(const volatile uint32_t *)(header + 4);
    _snprintf_s(g_label_text, sizeof(g_label_text), _TRUNCATE, "Quick save %s", clock);
    label_glyphs();
    if (_wfopen_s(&file, g_label_path, L"w") != 0 || file == NULL) {
        log_warn("quicksave: could not write sh4_60fps_quicksave.txt; the list label lasts this run");
        return;
    }
    fprintf(file, "%d %08X %s\n", slot, (unsigned)g_label_playtime, clock);
    fclose(file);
}

/* Called from the thunk for every used row of the slot list. row = card
 * directory + slot * 0x30 (ESI at the call), so the slot header is row + 0x20.
 * Returns 1 when it drew the row's label itself. */
static int __cdecl label_draw(const uint8_t *row, int slot, int x, int y)
{
    int drawn = 0;
    if (g_label_slot == 0 || slot != g_label_slot - 1 || row == NULL) {
        return 0;
    }
    __try {
        if (*(const volatile uint32_t *)(row + 0x24) == g_label_playtime) {
            ((TextDrawFn)(uintptr_t)VA_TEXT_DRAW)(g_label_glyphs, x, y);
            ((TextResetFn)(uintptr_t)VA_TEXT_RESET)(0);
            drawn = 1;
        }
    } __except (1) {
        drawn = 0;
    }
    return drawn;
}

/* Replaces CALL 0x50B580 at 0x5700C5 (cdecl, 4 args, the caller pops them).
 * On entry: [esp] = return, [esp+4] = 0, [esp+8] = message, [esp+0xC] = x,
 * [esp+0x10] = y; ESI = row, EBP = slot. Rows that are not ours go on to
 * 0x50B580 with the stack untouched. */
__declspec(naked) void quicksave_label_thunk(void)
{
    __asm {
        push dword ptr [esp + 0x10]
        push dword ptr [esp + 0x10]
        push ebp
        push esi
        call label_draw
        add esp, 16
        test eax, eax
        jnz drawn
        mov eax, 0x0050B580 /* VA_LABEL_DRAW */
        jmp eax
    drawn:
        ret
    }
}

static int menu_code_ok(void)
{
    size_t i;
    for (i = 0; i < _countof(g_menu_code); ++i) {
        if (memcmp((const void *)(uintptr_t)g_menu_code[i].va, g_menu_code[i].bytes,
                   sizeof(g_menu_code[i].bytes)) != 0) {
            log_warn("quicksave: save menu off: code at 0x%08X is not the expected build",
                     (unsigned)g_menu_code[i].va);
            return 0;
        }
    }
    return 1;
}

void quicksave_configure(int slot_1based, int label, int menu, const wchar_t *dll_dir)
{
    g_slot = (slot_1based >= 1 && slot_1based <= SAVE_SLOTS) ? slot_1based : 0;
    g_menu = (menu && menu_code_ok()) ? 1 : 0;
    if (g_menu && sh4_hotkey(SH4_KEY_QUICKSAVE) != 0) {
        log_line(0, "quicksave: key 0x%02X opens the save screen (dev; free play only)%s",
                 sh4_hotkey(SH4_KEY_QUICKSAVE),
                 g_slot != 0 ? "; Shift + key writes the quick save slot" : "");
    }
    g_label = (label && g_slot != 0) ? 1 : 0;
    if (g_label && dll_dir != NULL &&
        sh4_path_join(g_label_path, dll_dir, L"sh4_60fps_quicksave.txt")) {
        label_load();
        log_line(0, "quicksave: list label on (recorded: slot %d)", g_label_slot);
    }
    if (g_slot != 0 && sh4_hotkey(SH4_KEY_QUICKSAVE) != 0) {
        log_line(0, "quicksave: key 0x%02X writes save slot %d (dev; free play only)",
                 sh4_hotkey(SH4_KEY_QUICKSAVE), g_slot);
    } else if (sh4_hotkey(SH4_KEY_QUICKSAVE) != 0 && !g_menu) {
        log_warn("quicksave: [keys] quicksave is set but [dev] quicksave_slot is not 1..%d; off",
                 SAVE_SLOTS);
    }
}

int quicksave_enabled(void)
{
    return (g_slot != 0 || g_menu) && sh4_hotkey(SH4_KEY_QUICKSAVE) != 0;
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
    if (g_menu_open) {
        return "the save screen is still open";
    }
    return NULL;
}

/* Between two ticks: what the notebook's start event and its handler's state 0 do. */
static void menu_open(void)
{
    const char *why = blocked_reason();
    int opened = 0;
    if (why == NULL && rd(VA_MENU_ALLOWED) == 0) {
        why = "the game allows no menu here";
    }
    if (why != NULL) {
        char text[64];
        log_line(0, "quicksave: save screen not now (%s)", why);
        _snprintf_s(text, sizeof(text), _TRUNCATE, "Save screen refused: %s", why);
        osd_show_quicksave(text, 1);
        MessageBeep(MB_ICONHAND);
        return;
    }
    __try {
        ((VoidFn)(uintptr_t)FN_NOTEBOOK_SETUP)();
        ((VoidFn)(uintptr_t)FN_PAUSE_OFF)();
        opened = ((IntFn)(uintptr_t)FN_MENU_OPEN)();
        if (opened) {
            ((SetCallbackFn)(uintptr_t)FN_MENU_CALLBACK)(FN_SAVE_CALLBACK);
        }
    } __except (1) {
        log_warn("quicksave: opening the save screen faulted");
        osd_show_quicksave("Save screen failed: the game faulted", 1);
        MessageBeep(MB_ICONHAND);
        return;
    }
    if (!opened) {
        /* Undo the setup: free the helper entity, pause flag back. */
        __try {
            void *helper = *(void *volatile *)(uintptr_t)VA_NB_HELPER;
            if (helper != NULL) {
                ((SlotFreeFn)(uintptr_t)FN_SLOT_FREE)(helper);
                *(void *volatile *)(uintptr_t)VA_NB_HELPER = NULL;
            }
            ((VoidFn)(uintptr_t)FN_PAUSE_ON)();
        } __except (1) {
        }
        log_warn("quicksave: the menu request was refused (menu %d, request %d)", rd(VA_MENU),
                 rd(VA_MENU_REQ));
        osd_show_quicksave("Save screen refused by the game", 1);
        MessageBeep(MB_ICONHAND);
        return;
    }
    g_menu_open = 1;
    g_menu_since = GetTickCount();
    log_line(0, "quicksave: save screen opened (world %d scene %d)", rd(VA_WORLD), rd(VA_SCENE));
}

/* Every frame while it is open: the handler's state 1. */
static void menu_poll(void)
{
    DWORD age = GetTickCount() - g_menu_since;
    if (*(volatile uint8_t *)(uintptr_t)VA_NB_DONE != 0) {
        *(volatile float *)(uintptr_t)VA_NB_FADE = 0.0f;
        ((VoidFn)(uintptr_t)FN_PAUSE_ON)();
        g_menu_open = 0;
        log_line(0, "quicksave: save screen closed after %lu ms (world %d scene %d)",
                 (unsigned long)age, rd(VA_WORLD), rd(VA_SCENE));
        return;
    }
    /* The menu went away without the callback finishing (state change, load):
     * put the pause flag back so play is not left paused. */
    if (age > 3000 && rd(VA_MENU) == 0 && rd(VA_MENU_REQ) == 0) {
        ((VoidFn)(uintptr_t)FN_PAUSE_ON)();
        g_menu_open = 0;
        log_warn("quicksave: the save screen ended without its done flag; pause flag restored");
    }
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
    int lent;
    char text[64];
    if (sh4_hotkey(SH4_KEY_QUICKSAVE) == 0) {
        return;
    }
    if (g_menu_open) {
        menu_poll();
    }
    down = sh4_hotkey_down(SH4_KEY_QUICKSAVE);
    if (!down || g_was_down || !game_has_focus()) {
        g_was_down = down;
        return;
    }
    g_was_down = down;
    if (g_menu && (GetAsyncKeyState(VK_SHIFT) & 0x8000) == 0) {
        menu_open();
        return;
    }
    if (g_slot == 0) {
        /* The key is set but [dev] quicksave_slot is not (logged at start-up):
         * no save and no beep, as before; only the on-screen reason. */
        osd_show_quicksave("Quick save off: no save slot set", 1);
        return;
    }
    why = blocked_reason();
    if (why != NULL) {
        log_line(0, "quicksave: not now (%s)", why);
        _snprintf_s(text, sizeof(text), _TRUNCATE, "Quick save refused: %s", why);
        osd_show_quicksave(text, 1);
        MessageBeep(MB_ICONHAND);
        return;
    }
    /* The writer encrypts the card directory and the game state into the work
     * buffer 0x0107CD68 (0x5A30 bytes). The save and load screens allocate it
     * (0x4FBD10) and free it again (0x4FBD30), so in free play it is often
     * NULL and step 2 faulted at 0x4FBD95. Lend it a buffer of our own for the
     * call and put the NULL back. */
    lent = *g_work_ptr == NULL;
    if (lent) {
        *g_work_ptr = g_work;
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
        if (lent) {
            *g_work_ptr = NULL;
        }
        log_warn("quicksave: the save writer faulted after %d call(s)", calls);
        osd_show_quicksave("Quick save failed: the save writer faulted", 1);
        MessageBeep(MB_ICONHAND);
        return;
    }
    if (lent) {
        *g_work_ptr = NULL;
    }
    if (result == 0) {
        log_line(0, "quicksave: slot %d written (world %d scene %d, %d calls%s)", g_slot,
                 rd(VA_WORLD), rd(VA_SCENE), calls, lent ? ", DLL work buffer" : "");
        label_record(g_slot);
        _snprintf_s(text, sizeof(text), _TRUNCATE, "Saved to slot %d", g_slot);
        osd_show_quicksave(text, 0);
        MessageBeep(MB_OK);
    } else {
        log_warn("quicksave: slot %d not written (result %d after %d calls)", g_slot, result, calls);
        _snprintf_s(text, sizeof(text), _TRUNCATE, "Quick save failed: slot %d not written", g_slot);
        osd_show_quicksave(text, 1);
        MessageBeep(MB_ICONHAND);
    }
}
