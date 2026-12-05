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

/* [dev] quickload + [keys] quickload. The key opens the same save screen with
 * g_ql_mode set; the site dev-quickload-confirm sends the list's confirm call
 * (CALL 0x56F940 at 0x571316) to quickload_confirm_thunk, which records the
 * chosen slot and closes the screen instead of saving. Shift + key takes the
 * card directory's latest slot (+0x04, set by the slot writer 0x4FC300).
 * The load then follows the game's own path (way A,
 * docs/architecture/TICK-HUNT.md, "Quick load"): the main loop's quit fade
 * (0x0107BF60 = 1, as the pause menu's quit does at 0x4F91F5) tears the world
 * down into the title (state 3); when the title menu 0x52A760 waits for a
 * choice (stack [3, 2, 3]) the DLL writes what its case 3 writes for item 2,
 * "Load" (next state 4); when the load screen 0x571B40 shows its list (stack
 * [4, 2, 7]) the DLL sets the list cursor 0x013D1A0C and the screen's state to
 * 100, which is what confirming a slot does (then read 0x56F220, state 6).
 *
 * [dev] quickload = 2 (way B) skips the title. The quit's teardown (main loop,
 * 0x415163..0x4151B7) ends with the stack at [3] and is followed by Present, so
 * the frame hook sees the world gone and the title not yet started. There it
 * reads the slot into the staging buffer 0x0107CD70 (0x56F220), copies the
 * header values the load screen's state 0x67 copies, sets what the title sets
 * for "Load" (0x00FD5A74 = 1, 0x00FD5A78 = 0) and the stack to [4, 2, 998]: the
 * load screen's last step (0x5729DE), which the game then runs itself on the
 * next tick (0x414A00, 0x4F53F0, stack [6, 2, 1, 0]). That step returns before
 * the screen draws anything, so none of its textures are needed. Anything
 * unexpected before the stack is written falls back to the way through the
 * title. */
#define VA_STATE_STACK 0x01236D4Cu   /* int[15]; 0x555C50 writes [depth] */
#define VA_LOOP_FADE 0x0107BF60u     /* main loop fade: 1 starts the quit to the title */
#define VA_QUIT_SOUND 0x0062FFE0u    /* set with it by the pause menu's quit (read by 0x4F8B40) */
#define VA_FPS 0x005D5248u
#define VA_TITLE_ITEM 0x00655284u    /* title menu: chosen item */
#define VA_TITLE_NEXT 0x00655280u    /* title menu: next game state (returned by 0x52A760) */
#define VA_TITLE_FLAG 0x01093ADCu    /* set to 2 on a choice */
#define VA_TITLE_TIMER 0x010928A4u   /* fps x 60 on a choice */
#define VA_TITLE_STEP 0x010928A0u    /* float 128 / fps on a choice (fade-out step) */
#define TITLE_ITEM_LOAD 2            /* table 0x65513C + 2 x 0x10 = 4 (the load screen) */
#define GAME_STATE_LOAD 4
#define VA_LOAD_CURSOR 0x013D1A0Cu   /* load list cursor (0x571B40 state 100, 0x56F220) */
#define LOAD_LIST_STATE 7
#define LOAD_CONFIRM_STATE 100
#define SAVE_SCREEN_CLOSE 8          /* 0x571130 state 8: free, done flag 0x013D1A3C */
#define FN_SAVE_CONFIRM 0x0056F940u
#define FN_SOUND 0x0056CC40u         /* (id) */
#define SOUND_BUZZER 0x9C44u         /* what 0x571130 plays for an unusable slot */
#define QL_TIMEOUT_MS 60000u
#define VA_STATE_DEPTH 0x01236D48u
#define SLOT_READER 0x0056F220u       /* (0, step, slot): the counterpart of SAVE_SLOT_WRITER */
#define LOAD_FINISH_STATE 998         /* 0x3E6 of 0x571B40 */
#define LABEL_CLEARED_GAME 0x12       /* header +0x10: the load screen asks what to load */
#define VA_OPTIONS_LOADED 0x013D1970u /* 0 = the load screen also takes the options from the card */
#define VA_LOAD_SLOT 0x013D1A9Cu      /* state 100: = the cursor */
#define VA_LOAD_CHOICE 0x013D1AC4u    /* state 100: = 0 (cleared-game choice) */
#define VA_LOAD_FADE 0x013D1AACu
#define VA_LOAD_HDR_0C 0x013D1A90u    /* state 0x67: slot header +0x1C */
#define VA_LOAD_HDR_14 0x013D1AA0u    /* header +0x24, signed byte */
#define VA_LOAD_HDR_15 0x013D1A68u    /* header +0x25, signed byte */
#define VA_START_MODE 0x00FD5A74u     /* 1 = load the staged save (read by 0x4F53F0 and 0x4FA4D2) */
#define VA_START_EXTRA 0x00FD5A78u
#define VA_STATE4_INPUT 0x006E8E88u   /* = 1 by 0x4052D0 in state 4 sub 0 */
#define VA_HEAP_BASE 0x011B6000u
#define VA_HEAP_TOP 0x011B6004u
#define VA_HEAP_END 0x011B6008u
#define PLAY_STATE 4                  /* stack [6, 2, 1, n, 4]: playing */

typedef void(__cdecl *SoundFn)(int id);

/* Outside free play (docs/validation/12-quickload-death-2026-12-05.md):
 * - Henry dying (HP <= 0, player state 100/101 = the death clip, the world
 *   still running, stack [6, 2, 1, n != 0/3]): the key cuts the death short with
 *   the quit's teardown at once (fade state 3, overlay alpha 0x80, as at the end
 *   of the fade), so the game's own exit to the title cannot start inside our
 *   fade. Shift + key then loads like the free-play key; the key alone goes
 *   through the title to the game's own load list.
 * - The game's exit after the death (HP <= 0, stack [6, 2, 1, 3], [6, 2, 2..],
 *   [6, 3]): the key waits for the title the game is going to and continues
 *   from there, through the title.
 * - The title menu (stack [3, ...]): Shift + key chooses Load and the latest
 *   slot; the key alone chooses Load and stops at the list.
 * - The game's own load list (stack [4, 2, 7]): Shift + key confirms the
 *   latest slot. */
#define VA_HP 0x010A0F28u             /* player HP (float) */
#define VA_QUIT_ALPHA 0x00ED5770u     /* quit fade overlay alpha, 0..0x80 */
#define QUIT_ALPHA_FULL 0x80
#define QUIT_TEARDOWN 3               /* 0x0107BF60 = 3: teardown on the next loop pass (0x415163) */
#define PSTATE_DEATH 100              /* 100: the death clip; 101: its end */
#define GAME_STATE_TITLE 3

static int g_ql;                  /* [dev] quickload, after the code check */
static volatile int g_ql_mode;    /* 1 while the save screen is open as a load list */
static int g_ql_slot = -1;        /* 0-based slot to load, -1 = open the list only */
static int g_ql_stage;            /* 0 idle, 1 quit fade, 2 title, 3 load list, 4 direct load running */
static int g_ql_direct;           /* [dev] quickload = 2, after the code check */
static int g_ql_title;            /* this load goes through the title even when direct is on */

/* What the direct load relies on: the teardown before Present, the load
 * state's handler, the slot reader and the load screen's last step. */
static const struct {
    uint32_t va;
    uint8_t bytes[16];
} g_direct_code[] = {
    {0x00415163u, {0x89, 0x35, 0x60, 0xBF, 0x07, 0x01, 0xE8, 0x92, 0xF8, 0xFF, 0xFF, 0xE8, 0x7D, 0x0A, 0x14, 0x00}},
    {0x00415173u, {0x6A, 0x03, 0x56, 0xE8, 0x95, 0x0A, 0x14, 0x00, 0xE8, 0xD0, 0x23, 0x10, 0x00, 0xE8, 0x9B, 0x9C}},
    {0x0042CF10u, {0xE8, 0x0B, 0x8D, 0x12, 0x00, 0xE8, 0x26, 0x8D, 0x12, 0x00, 0x83, 0xF8, 0x04, 0x77, 0x1A, 0xFF}},
    {0x0056F220u, {0x8B, 0x44, 0x24, 0x08, 0x85, 0xC0, 0x75, 0x0A, 0xC7, 0x05, 0x78, 0x19, 0x3D, 0x01, 0x00, 0x00}},
    {0x00571B4Du, {0xE8, 0xEE, 0x4E, 0xFE, 0xFF, 0x83, 0xC4, 0x04, 0xE8, 0xC6, 0x40, 0xFE, 0xFF, 0xE8, 0x81, 0xDC}},
    {0x005728CEu, {0x2D, 0xE6, 0x03, 0x00, 0x00, 0x0F, 0x84, 0x05, 0x01, 0x00, 0x00, 0x48, 0x0F, 0x84, 0xBD, 0xFC}},
    {0x00572A01u, {0xE8, 0xFA, 0x1F, 0xEA, 0xFF, 0xE8, 0xE5, 0x29, 0xF8, 0xFF, 0xE8, 0xE0, 0x31, 0xFE, 0xFF, 0x6A}},
};
static DWORD g_ql_since;
static int g_ql_was_down;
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
    return ((g_slot != 0 || g_menu) && sh4_hotkey(SH4_KEY_QUICKSAVE) != 0) ||
           (g_ql && sh4_hotkey(SH4_KEY_QUICKLOAD) != 0);
}

static int direct_code_ok(void)
{
    size_t i;
    for (i = 0; i < _countof(g_direct_code); ++i) {
        if (memcmp((const void *)(uintptr_t)g_direct_code[i].va, g_direct_code[i].bytes,
                   sizeof(g_direct_code[i].bytes)) != 0) {
            log_warn("quickload: direct load off (through the title instead): code at 0x%08X is not "
                     "the expected build", (unsigned)g_direct_code[i].va);
            return 0;
        }
    }
    return 1;
}

void quickload_configure(int mode)
{
    g_ql = (mode && sh4_hotkey(SH4_KEY_QUICKLOAD) != 0 && menu_code_ok()) ? 1 : 0;
    g_ql_direct = (g_ql && mode == 2 && direct_code_ok()) ? 1 : 0;
    if (g_ql) {
        log_line(0, "quickload: key 0x%02X opens the save screen as a load list; Shift + key loads "
                    "the latest save; %s (dev; in free play, while Henry dies, after the death, at the "
                    "title and in the load list)", sh4_hotkey(SH4_KEY_QUICKLOAD),
                 g_ql_direct ? "loads directly" : "loads through the title");
    } else if (mode) {
        log_warn("quickload: [dev] quickload = %d needs [keys] quickload; off", mode);
    }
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
    if (g_ql_stage != 0) {
        return "a quick load is running";
    }
    return NULL;
}

/* Between two ticks: what the notebook's start event and its handler's state 0 do. */
static int menu_open(void)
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
        return 0;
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
        return 0;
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
        return 0;
    }
    g_menu_open = 1;
    g_menu_since = GetTickCount();
    log_line(0, "quicksave: save screen opened%s (world %d scene %d)", g_ql_mode ? " as a load list" : "",
             rd(VA_WORLD), rd(VA_SCENE));
    return 1;
}

static void quickload_start(int slot);
static int game_has_focus(void);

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
        if (g_ql_mode) {
            g_ql_mode = 0;
            if (g_ql_slot >= 0) {
                quickload_start(g_ql_slot);
            } else {
                log_line(0, "quickload: cancelled");
            }
        }
        return;
    }
    /* The menu went away without the callback finishing (state change, load):
     * put the pause flag back so play is not left paused. */
    if (age > 3000 && rd(VA_MENU) == 0 && rd(VA_MENU_REQ) == 0) {
        ((VoidFn)(uintptr_t)FN_PAUSE_ON)();
        g_menu_open = 0;
        g_ql_mode = 0;
        log_warn("quicksave: the save screen ended without its done flag; pause flag restored");
    }
}

/* ---- quick load ---- */

static int32_t *stack_at(int i)
{
    return (int32_t *)(uintptr_t)(VA_STATE_STACK + 4u * (uint32_t)i);
}

static int slot_used(int slot)
{
    const volatile int16_t *header;
    if (slot < 0 || slot >= SAVE_SLOTS) {
        return 0;
    }
    header = (const volatile int16_t *)(uintptr_t)(VA_CARD_DIR + 0x20u + (uint32_t)slot * 0x30u);
    return *header == SLOT_HEADER_USED;
}

/* Called by the thunk with the save screen entity (ESI) and its cursor. */
static int __cdecl quickload_pick(uint8_t *entity, int slot)
{
    if (!slot_used(slot)) {
        ((SoundFn)(uintptr_t)FN_SOUND)(SOUND_BUZZER);
        log_line(0, "quickload: slot %d is empty", slot + 1);
        return 0;
    }
    g_ql_slot = slot;
    *(volatile uint16_t *)(entity + 0x410) = SAVE_SCREEN_CLOSE;
    log_line(0, "quickload: slot %d picked", slot + 1);
    return 0;
}

/* Replaces CALL 0x56F940 at 0x571316 (cdecl, 2 args, the caller pops them):
 * [esp] = return, [esp+4] = cursor, [esp+8] = 0x013D1A64; ESI = entity. */
__declspec(naked) void quickload_confirm_thunk(void)
{
    __asm {
        mov eax, g_ql_mode
        test eax, eax
        jnz pick
        mov eax, 0x0056F940 /* FN_SAVE_CONFIRM */
        jmp eax
    pick:
        push dword ptr [esp + 4]
        push esi
        call quickload_pick
        add esp, 8
        ret
    }
}

static void quickload_start(int slot)
{
    char text[64];
    if (rd(VA_LOOP_FADE) != 0) {
        log_warn("quickload: the main loop fade is busy (%d); not loading", rd(VA_LOOP_FADE));
        osd_show_quicksave("Quick load refused: a fade is running", 1);
        g_ql_slot = -1;
        return;
    }
    g_ql_slot = slot;
    g_ql_title = 0;
    *(volatile int32_t *)(uintptr_t)VA_QUIT_SOUND = 1;
    *(volatile int32_t *)(uintptr_t)VA_LOOP_FADE = 1;
    g_ql_stage = 1;
    g_ql_since = GetTickCount();
    log_line(0, "quickload: loading slot %d: %s (world %d scene %d)", slot + 1,
             g_ql_direct ? "directly" : "quit to the title", rd(VA_WORLD), rd(VA_SCENE));
    _snprintf_s(text, sizeof(text), _TRUNCATE, "Loading slot %d", slot + 1);
    osd_show_quicksave(text, 0);
}

static void quickload_abort(const char *why)
{
    log_warn("quickload: stopped (%s; stack %d %d %d)", why, *stack_at(0), *stack_at(1), *stack_at(2));
    osd_show_quicksave("Quick load stopped; load from the title", 1);
    g_ql_stage = 0;
    g_ql_slot = -1;
    g_ql_title = 0;
}

static void log_heap(const char *when)
{
    uint32_t base = (uint32_t)rd(VA_HEAP_BASE);
    log_line(0, "quickload: game heap %s: %u of %u KB", when, ((uint32_t)rd(VA_HEAP_TOP) - base) / 1024u,
             ((uint32_t)rd(VA_HEAP_END) - base) / 1024u);
}

/* Right after the quit's teardown, before the title's first tick: stage the
 * slot and hand over to the load screen's last step. Returns 0 with the game's
 * state as the quit left it when the title has to do it. */
static int quickload_direct(int slot)
{
    const uint8_t *header = (const uint8_t *)(uintptr_t)(VA_CARD_DIR + 0x20u + (uint32_t)slot * 0x30u);
    const char *why = NULL;
    int result = -99;
    int calls = 0;
    void *old_work;
    int i;
    if (rd(VA_STATE_DEPTH) != 0 || *stack_at(1) != 0 || *stack_at(2) != 0) {
        why = "the title has started";
    } else if (!slot_used(slot)) {
        why = "the slot is empty";
    } else if (*(const volatile int32_t *)(header + 0x10) == LABEL_CLEARED_GAME) {
        why = "a cleared-game save asks what to load";
    } else if (rd(VA_OPTIONS_LOADED) == 0) {
        why = "the options have not been read from the save file";
    }
    if (why != NULL) {
        log_line(0, "quickload: not directly (%s); through the title", why);
        return 0;
    }
    log_heap("after the quit");
    old_work = *g_work_ptr; /* as for the quick save: NULL or stale */
    *g_work_ptr = g_work;
    __try {
        SaveWriterFn read = (SaveWriterFn)(uintptr_t)SLOT_READER;
        result = read(0, 0, slot);
        ++calls;
        while (result == 1 && calls < 8) {
            result = read(0, 1, slot);
            ++calls;
        }
    } __except (1) {
        result = -98;
    }
    *g_work_ptr = old_work;
    if (result != 0) {
        log_warn("quickload: reading slot %d failed (result %d after %d calls); through the title",
                 slot + 1, result, calls);
        return 0;
    }
    /* Load screen, state 100 and state 0x67 (the directory +0x3C/+0x44/+0x45
     * + slot * 0x30 is the slot header +0x1C/+0x24/+0x25). */
    *(volatile int32_t *)(uintptr_t)VA_LOAD_CURSOR = slot;
    *(volatile int32_t *)(uintptr_t)VA_LOAD_SLOT = slot;
    *(volatile int32_t *)(uintptr_t)VA_LOAD_CHOICE = 0;
    *(volatile int32_t *)(uintptr_t)VA_LOAD_HDR_0C = *(const volatile int32_t *)(header + 0x1C);
    *(volatile int32_t *)(uintptr_t)VA_LOAD_HDR_14 = *(const volatile int8_t *)(header + 0x24);
    *(volatile int32_t *)(uintptr_t)VA_LOAD_HDR_15 = *(const volatile int8_t *)(header + 0x25);
    *(volatile int32_t *)(uintptr_t)VA_LOAD_FADE = 0;
    /* Title, "Load" chosen (0x52AA5B..), and state 4 sub 0. */
    *(volatile int32_t *)(uintptr_t)VA_START_EXTRA = 0;
    *(volatile int32_t *)(uintptr_t)VA_START_MODE = 1;
    *(volatile int32_t *)(uintptr_t)VA_STATE4_INPUT = 1;
    for (i = 3; i < 15; ++i) {
        *stack_at(i) = 0;
    }
    *stack_at(2) = LOAD_FINISH_STATE;
    *stack_at(1) = 2;
    *stack_at(0) = GAME_STATE_LOAD;
    log_line(0, "quickload: slot %d read (%d calls) -> load screen state %d", slot + 1, calls,
             LOAD_FINISH_STATE);
    return 1;
}

/* Every frame: drive the title and the load screen once a load is under way. */
static void quickload_frame(void)
{
    if (g_ql_stage == 0) {
        return;
    }
    if (GetTickCount() - g_ql_since > QL_TIMEOUT_MS) {
        quickload_abort(g_ql_stage == 4 ? "timeout before play" : "timeout");
        return;
    }
    __try {
        switch (g_ql_stage) {
        case 1: /* quit fade, then the title */
            if (*stack_at(0) == GAME_STATE_TITLE) {
                if (g_ql_direct && !g_ql_title && g_ql_slot >= 0 && quickload_direct(g_ql_slot)) {
                    g_ql_stage = 4;
                    break;
                }
                g_ql_stage = 2;
                log_line(0, "quickload: at the title");
            }
            break;
        case 2: /* the title menu waits for a choice: choose Load */
            if (*stack_at(0) != 3) {
                quickload_abort("left the title");
            } else if (*stack_at(1) == 2 && *stack_at(2) == 3) {
                int fps = rd(VA_FPS) > 0 ? rd(VA_FPS) : 30;
                *(volatile int32_t *)(uintptr_t)VA_TITLE_ITEM = TITLE_ITEM_LOAD;
                *(volatile int32_t *)(uintptr_t)VA_TITLE_FLAG = 2;
                *(volatile int32_t *)(uintptr_t)VA_TITLE_TIMER = fps * 60;
                *(volatile float *)(uintptr_t)VA_TITLE_STEP = 128.0f / (float)fps;
                *(volatile int32_t *)(uintptr_t)VA_TITLE_NEXT = GAME_STATE_LOAD;
                *stack_at(2) = 4;
                g_ql_stage = 3;
                log_line(0, "quickload: title menu -> Load");
            }
            break;
        case 3: /* the load list is up: confirm the slot */
            if (*stack_at(0) == GAME_STATE_LOAD && *stack_at(1) == 2 && *stack_at(2) == LOAD_LIST_STATE) {
                if (g_ql_slot < 0) {
                    log_line(0, "quickload: the load list is open");
                    g_ql_stage = 0;
                    g_ql_title = 0;
                    break;
                }
                if (!slot_used(g_ql_slot)) {
                    quickload_abort("the slot is empty in the load list");
                    break;
                }
                *(volatile int32_t *)(uintptr_t)VA_LOAD_CURSOR = g_ql_slot;
                *stack_at(2) = LOAD_CONFIRM_STATE;
                log_line(0, "quickload: load list -> slot %d", g_ql_slot + 1);
                g_ql_stage = 0;
                g_ql_slot = -1;
                g_ql_title = 0;
            } else if (*stack_at(0) == 6) {
                quickload_abort("back in game");
            }
            break;
        case 4: /* direct: the game builds the saved world */
            if (*stack_at(0) == 6 && *stack_at(1) == 2 && *stack_at(2) == 1 &&
                *stack_at(3) != 0 && *stack_at(4) == PLAY_STATE) {
                log_line(0, "quickload: slot %d in play after %lu ms (world %d scene %d)", g_ql_slot + 1,
                         (unsigned long)(GetTickCount() - g_ql_since), rd(VA_WORLD), rd(VA_SCENE));
                log_heap("in play");
                g_ql_stage = 0;
                g_ql_slot = -1;
                g_ql_title = 0;
            } else if (*stack_at(0) == 3) {
                quickload_abort("the game went to the title");
            }
            break;
        }
    } __except (1) {
        quickload_abort("fault");
    }
}

static void quickload_refuse(const char *why)
{
    char text[64];
    log_line(0, "quickload: not now (%s)", why);
    _snprintf_s(text, sizeof(text), _TRUNCATE, "Quick load refused: %s", why);
    osd_show_quicksave(text, 1);
    MessageBeep(MB_ICONHAND);
}

/* Outside free play (see the note at VA_HP). Returns 1 when the key was
 * handled here, 0 when the free-play rules apply. */
static int quickload_key_outside_play(int shift)
{
    int s0 = *stack_at(0), s1 = *stack_at(1), s2 = *stack_at(2), s3 = *stack_at(3);
    int slot = -1;
    int dying = 0, exiting = 0;
    char text[64];
    if (s0 == GAME_STATE_LOAD && s1 == 2 && s2 == LOAD_LIST_STATE) {
        if (!shift) {
            osd_show_quicksave("The load list is open", 0);
            return 1;
        }
    } else if (s0 == 6) {
        if (!(*(volatile float *)(uintptr_t)VA_HP <= 0.0f) || blocked_reason() == NULL) {
            return 0;
        }
        dying = s1 == 2 && s2 == 1 && s3 != 0 && s3 != 3 && rd(VA_PSTATE) >= PSTATE_DEATH &&
                rd(VA_PSTATE) <= PSTATE_DEATH + 1 && rd(VA_MENU) == 0 && rd(VA_MENU_REQ) == 0 &&
                rd(VA_LOOP_FADE) == 0 && !g_menu_open;
        exiting = (s1 == 2 && s2 == 1 && s3 == 3) || (s1 == 2 && s2 >= 2) || s1 == 3;
        if (!dying && !exiting) {
            return 0;
        }
    } else if (s0 != GAME_STATE_TITLE) {
        return 0;
    }
    if (shift) {
        slot = rd(VA_CARD_DIR + 4u);
        if (!slot_used(slot)) {
            log_line(0, "quickload: no latest save in the card directory (slot %d); the key alone opens "
                        "the load list", slot);
            quickload_refuse("load a save first");
            return 1;
        }
    }
    g_ql_slot = slot;
    g_ql_since = GetTickCount();
    if (s0 == GAME_STATE_LOAD) {
        g_ql_title = 1;
        g_ql_stage = 3;
        log_line(0, "quickload: from the load list: slot %d", slot + 1);
    } else if (s0 == GAME_STATE_TITLE) {
        g_ql_title = 1;
        g_ql_stage = 2;
        log_line(0, "quickload: from the title: %s", slot >= 0 ? "latest save" : "load list");
    } else if (dying) {
        /* The quit's teardown on the next loop pass, as at the end of its fade. */
        g_ql_title = slot < 0;
        *(volatile int32_t *)(uintptr_t)VA_QUIT_SOUND = 1;
        *(volatile int32_t *)(uintptr_t)VA_QUIT_ALPHA = QUIT_ALPHA_FULL;
        *(volatile int32_t *)(uintptr_t)VA_LOOP_FADE = QUIT_TEARDOWN;
        g_ql_stage = 1;
        log_line(0, "quickload: Henry is dying (player state %d, stack %d %d %d %d): %s (world %d scene %d)",
                 rd(VA_PSTATE), s0, s1, s2, s3, slot >= 0 ? "loading the latest save" : "to the load list",
                 rd(VA_WORLD), rd(VA_SCENE));
    } else {
        /* The game is already on its way to the title: wait for it. */
        g_ql_title = 1;
        g_ql_stage = 1;
        log_line(0, "quickload: after the death (stack %d %d %d %d): waiting for the title, then %s", s0, s1,
                 s2, s3, slot >= 0 ? "the latest save" : "the load list");
    }
    if (slot >= 0) {
        _snprintf_s(text, sizeof(text), _TRUNCATE, "Loading slot %d", slot + 1);
    } else {
        _snprintf_s(text, sizeof(text), _TRUNCATE, "Opening the load list");
    }
    osd_show_quicksave(text, 0);
    return 1;
}

static void quickload_key(void)
{
    int down = sh4_hotkey_down(SH4_KEY_QUICKLOAD);
    int shift;
    const char *why;
    if (!down || g_ql_was_down || !game_has_focus()) {
        g_ql_was_down = down;
        return;
    }
    g_ql_was_down = down;
    if (g_ql_stage != 0) {
        return;
    }
    shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    __try {
        if (quickload_key_outside_play(shift)) {
            return;
        }
    } __except (1) {
        log_warn("quickload: reading the game state faulted");
        return;
    }
    if (shift) {
        int slot = rd(VA_CARD_DIR + 4u);
        why = blocked_reason();
        if (why == NULL && !slot_used(slot)) {
            why = "no latest save yet";
        }
        if (why != NULL) {
            char text[64];
            log_line(0, "quickload: not now (%s)", why);
            _snprintf_s(text, sizeof(text), _TRUNCATE, "Quick load refused: %s", why);
            osd_show_quicksave(text, 1);
            MessageBeep(MB_ICONHAND);
            return;
        }
        quickload_start(slot);
        return;
    }
    g_ql_slot = -1;
    g_ql_mode = 1;
    if (!menu_open()) {
        g_ql_mode = 0;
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
    void *old_work;
    char text[64];
    if (g_menu_open) {
        menu_poll();
    }
    if (g_ql) {
        quickload_frame();
        if (sh4_hotkey(SH4_KEY_QUICKLOAD) != 0) {
            quickload_key();
        }
    }
    if (sh4_hotkey(SH4_KEY_QUICKSAVE) == 0) {
        return;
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
     * (0x4FBD10). Leaving them by the back way frees it (0x4FBD30), so it can
     * be NULL here (step 2 then faulted at 0x4FBD95); a load does not (the
     * load screen's last step 0x5729DE only resets the heap under it), so it
     * can also point into memory the world has taken since. Always lend the
     * writer a buffer of our own and put the old pointer back. */
    old_work = *g_work_ptr;
    *g_work_ptr = g_work;
    __try {
        SaveWriterFn write = (SaveWriterFn)(uintptr_t)SAVE_SLOT_WRITER;
        result = write(0, 0, g_slot - 1);
        ++calls;
        while (result == 1 && calls < 8) {
            result = write(0, 1, g_slot - 1);
            ++calls;
        }
    } __except (1) {
        *g_work_ptr = old_work;
        log_warn("quicksave: the save writer faulted after %d call(s)", calls);
        osd_show_quicksave("Quick save failed: the save writer faulted", 1);
        MessageBeep(MB_ICONHAND);
        return;
    }
    *g_work_ptr = old_work;
    if (result == 0) {
        log_line(0, "quicksave: slot %d written (world %d scene %d, %d calls; the game's work buffer was 0x%08X)",
                 g_slot, rd(VA_WORLD), rd(VA_SCENE), calls, (unsigned)(uintptr_t)old_work);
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
