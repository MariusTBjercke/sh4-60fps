#include "chain.h"
#include "log.h"
#include "telemetry.h"

#include <windows.h>

/* Exports of the d3d8 proxy slot. The game imports only Direct3DCreate8; the
 * other three are part of the module's public surface and are forwarded too.
 *
 * Parameter counts are not cosmetic: on x86 __stdcall the callee cleans the
 * stack, so the export must pop exactly what its caller pushed. The counts here
 * are the ones the installed GOG wrapper returns with (ret 4 / ret 10h / ret
 * 14h / ret) and are recorded in docs/re/INSTALLED-STACK.md. */

typedef void *(WINAPI *PFN_Direct3DCreate8)(UINT sdk_version);
typedef int(WINAPI *PFN_ValidatePixelShader)(void *function, void *declaration, int run_time,
                                             char **error_message);
typedef int(WINAPI *PFN_ValidateVertexShader)(void *function, void *declaration, void *shader,
                                              int run_time, char **error_message);
typedef void(WINAPI *PFN_DebugSetMute)(void);

void *WINAPI Direct3DCreate8(UINT sdk_version)
{
    PFN_Direct3DCreate8 upstream = (PFN_Direct3DCreate8)chain_proc("Direct3DCreate8");
    if (upstream == NULL) {
        log_warn("proxy: Direct3DCreate8: no upstream, returning null");
        return NULL;
    }
    log_line(1, "proxy: Direct3DCreate8(0x%08X) -> upstream", (unsigned)sdk_version);
    {
        void *created = upstream(sdk_version);
        telemetry_wrap_d3d8(created);
        return created;
    }
}

int WINAPI ValidatePixelShader(void *function, void *declaration, int run_time,
                               char **error_message)
{
    PFN_ValidatePixelShader upstream =
        (PFN_ValidatePixelShader)chain_proc("ValidatePixelShader");
    if (upstream == NULL) {
        log_warn("proxy: ValidatePixelShader: no upstream, returning FALSE");
        return 0;
    }
    return upstream(function, declaration, run_time, error_message);
}

int WINAPI ValidateVertexShader(void *function, void *declaration, void *shader, int run_time,
                                char **error_message)
{
    PFN_ValidateVertexShader upstream =
        (PFN_ValidateVertexShader)chain_proc("ValidateVertexShader");
    if (upstream == NULL) {
        log_warn("proxy: ValidateVertexShader: no upstream, returning FALSE");
        return 0;
    }
    return upstream(function, declaration, shader, run_time, error_message);
}

void WINAPI DebugSetMute(void)
{
    PFN_DebugSetMute upstream = (PFN_DebugSetMute)chain_proc("DebugSetMute");
    if (upstream == NULL) {
        log_warn("proxy: DebugSetMute: no upstream, ignored");
        return;
    }
    upstream();
}
