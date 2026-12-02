#include "crashlog.h"

#include "log.h"

#include <windows.h>
#include <stdint.h>

#define CRASHLOG_MAX_BLOCKS 3
#define CRASHLOG_STACK_DWORDS 1024
#define CRASHLOG_MAX_RETURNS 24

static PVOID g_handler;
static volatile LONG g_blocks;
static uintptr_t g_text_lo;
static uintptr_t g_text_hi;

static int in_text(uintptr_t address)
{
    return address >= g_text_lo && address < g_text_hi;
}

/* A value on the stack is a return address when the bytes right before it are
 * a CALL: E8 rel32, FF 15 [abs], FF D0..D7 (call reg) or FF 50..57 disp8 /
 * FF 90..97 disp32 (call [reg+disp]). */
static int after_call(uintptr_t value, uintptr_t *target)
{
    const uint8_t *p = (const uint8_t *)value;
    *target = 0;
    if (!in_text(value) || value < g_text_lo + 6) {
        return 0;
    }
    if (p[-5] == 0xE8) {
        *target = value + (uintptr_t)(*(const int32_t *)(p - 4));
        return 1;
    }
    if (p[-6] == 0xFF && p[-5] == 0x15) {
        return 1;
    }
    if (p[-2] == 0xFF && (p[-1] & 0xF8) == 0xD0) {
        return 1;
    }
    if (p[-3] == 0xFF && (p[-2] & 0xF8) == 0x50) {
        return 1;
    }
    if (p[-6] == 0xFF && (p[-5] & 0xF8) == 0x90) {
        return 1;
    }
    return 0;
}

static int fatal_code(DWORD code)
{
    switch (code) {
    case EXCEPTION_ACCESS_VIOLATION:
    case EXCEPTION_ILLEGAL_INSTRUCTION:
    case EXCEPTION_INT_DIVIDE_BY_ZERO:
    case EXCEPTION_PRIV_INSTRUCTION:
    case EXCEPTION_STACK_OVERFLOW:
        return 1;
    default:
        return 0;
    }
}

static LONG CALLBACK on_exception(PEXCEPTION_POINTERS info)
{
    const EXCEPTION_RECORD *record = info->ExceptionRecord;
    const CONTEXT *context = info->ContextRecord;
    uintptr_t eip = (uintptr_t)context->Eip;
    const uint32_t *stack;
    const uint32_t *stack_end;
    NT_TIB *tib;
    int found = 0;
    LONG block;

    if (!fatal_code(record->ExceptionCode) || !in_text(eip)) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    block = InterlockedIncrement(&g_blocks);
    if (block > CRASHLOG_MAX_BLOCKS) {
        return EXCEPTION_CONTINUE_SEARCH;
    }

    if (record->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record->NumberParameters >= 2) {
        log_warn("crash: exception %08lX at %08X (%s %08lX), thread %lu, frame %u",
                 record->ExceptionCode, (unsigned)eip,
                 record->ExceptionInformation[0] == 1 ? "write" :
                 record->ExceptionInformation[0] == 8 ? "execute" : "read",
                 (unsigned long)record->ExceptionInformation[1], GetCurrentThreadId(),
                 *(volatile uint32_t *)(uintptr_t)0x013DC324);
    } else {
        log_warn("crash: exception %08lX at %08X, thread %lu, frame %u", record->ExceptionCode,
                 (unsigned)eip, GetCurrentThreadId(), *(volatile uint32_t *)(uintptr_t)0x013DC324);
    }
    log_line(0, "crash: eax=%08lX ebx=%08lX ecx=%08lX edx=%08lX esi=%08lX edi=%08lX ebp=%08lX esp=%08lX",
             context->Eax, context->Ebx, context->Ecx, context->Edx, context->Esi, context->Edi,
             context->Ebp, context->Esp);
    {
        const uint8_t *code = (const uint8_t *)eip;
        log_line(0, "crash: code at %08X: %02X %02X %02X %02X %02X %02X %02X %02X", (unsigned)eip,
                 code[0], code[1], code[2], code[3], code[4], code[5], code[6], code[7]);
    }

    tib = (NT_TIB *)NtCurrentTeb();
    stack = (const uint32_t *)(uintptr_t)context->Esp;
    stack_end = (const uint32_t *)tib->StackBase;
    if (stack < (const uint32_t *)tib->StackLimit || stack >= stack_end) {
        log_line(0, "crash: esp outside the thread stack, no return addresses");
        return EXCEPTION_CONTINUE_SEARCH;
    }
    {
        int i;
        log_line(0, "crash: stack words esp+0..+1C: %08X %08X %08X %08X %08X %08X %08X %08X",
                 stack + 0 < stack_end ? stack[0] : 0, stack + 1 < stack_end ? stack[1] : 0,
                 stack + 2 < stack_end ? stack[2] : 0, stack + 3 < stack_end ? stack[3] : 0,
                 stack + 4 < stack_end ? stack[4] : 0, stack + 5 < stack_end ? stack[5] : 0,
                 stack + 6 < stack_end ? stack[6] : 0, stack + 7 < stack_end ? stack[7] : 0);
        for (i = 0; i < CRASHLOG_STACK_DWORDS && stack + i < stack_end; ++i) {
            uintptr_t target = 0;
            if (after_call(stack[i], &target)) {
                if (target != 0) {
                    log_line(0, "crash:   esp+%03X  return %08X  (call %08X)", (unsigned)(i * 4),
                             stack[i], (unsigned)target);
                } else {
                    log_line(0, "crash:   esp+%03X  return %08X  (indirect call)", (unsigned)(i * 4),
                             stack[i]);
                }
                if (++found >= CRASHLOG_MAX_RETURNS) {
                    break;
                }
            }
        }
    }
    log_line(0, "crash: %d return address(es) into the exe; the game's own handling follows", found);
    return EXCEPTION_CONTINUE_SEARCH;
}

void crashlog_start(int enabled)
{
    HMODULE exe;
    const IMAGE_DOS_HEADER *dos;
    const IMAGE_NT_HEADERS32 *nt;
    const IMAGE_SECTION_HEADER *section;
    WORD i;

    if (!enabled || g_handler != NULL) {
        return;
    }
    exe = GetModuleHandleW(NULL);
    dos = (const IMAGE_DOS_HEADER *)exe;
    nt = (const IMAGE_NT_HEADERS32 *)((const uint8_t *)exe + dos->e_lfanew);
    section = IMAGE_FIRST_SECTION(nt);
    for (i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section) {
        if (section->Characteristics & IMAGE_SCN_MEM_EXECUTE) {
            g_text_lo = (uintptr_t)exe + section->VirtualAddress;
            g_text_hi = g_text_lo + section->Misc.VirtualSize;
            break;
        }
    }
    if (g_text_lo == 0) {
        log_warn("crash: no executable section found; [debug] crash_log is off");
        return;
    }
    g_handler = AddVectoredExceptionHandler(0, on_exception);
    if (g_handler == NULL) {
        log_warn("crash: AddVectoredExceptionHandler failed; [debug] crash_log is off");
        return;
    }
    log_line(0, "crash: [debug] crash_log on (exe code %08X-%08X, up to %d blocks)",
             (unsigned)g_text_lo, (unsigned)g_text_hi, CRASHLOG_MAX_BLOCKS);
}

void crashlog_stop(void)
{
    if (g_handler != NULL) {
        RemoveVectoredExceptionHandler(g_handler);
        g_handler = NULL;
    }
}
