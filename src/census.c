#include "census.h"

#include "d3d8_api.h"
#include "log.h"
#include "paths.h"
#include "sh4.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>

/* Item 07 census: is the D3D8 stream of one SH4 frame replayable?
 *
 * Every IDirect3DDevice8 slot is routed through a forwarder that counts the
 * call for the current presented frame. A handful of slots get typed
 * forwarders to answer the replay questions: draws outside BeginScene/EndScene,
 * DrawPrimitiveUP bytes, render-target switches, backbuffer reads, and buffer
 * or texture locks that rewrite a resource already drawn in the same frame.
 * Per-frame counts are folded into per-game-state totals and maxima and
 * written as JSON. Arguments and results are passed through unchanged. */

#define CENSUS_SLOTS SH4_D3DDEVICE_VTABLE_SIZE
#define CENSUS_STATES 9 /* game states 0..7; 8 = anything else */
#define CENSUS_WRITE_FRAMES 900u

#define SLOT_CREATE_TEXTURE 20
#define SLOT_CREATE_VERTEX_BUFFER 23
#define SLOT_CREATE_INDEX_BUFFER 24
#define SLOT_END_SCENE 35
#define SLOT_SET_TEXTURE 61
#define SLOT_DRAW_PRIMITIVE 70
#define SLOT_DRAW_INDEXED_PRIMITIVE 71
#define SLOT_DRAW_PRIMITIVE_UP 72
#define SLOT_DRAW_INDEXED_PRIMITIVE_UP 73
#define SLOT_SET_VERTEX_SHADER_CONSTANT 79
#define SLOT_SET_STREAM_SOURCE 83
#define SLOT_SET_INDICES 85
#define SLOT_SET_PIXEL_SHADER_CONSTANT 91

/* IDirect3DVertexBuffer8 / IDirect3DIndexBuffer8: Lock is slot 11.
 * IDirect3DTexture8: LockRect is slot 16 (d3d8.h order). */
#define RES_SLOT_BUFFER_LOCK 11
#define RES_SLOT_TEXTURE_LOCK_RECT 16
#define RES_VTABLE_COPY 32
#define RES_MAX_CLASSES 8

#define D3DUSAGE_RENDERTARGET_ 0x1u
#define D3DUSAGE_DYNAMIC_ 0x200u
#define D3DLOCK_READONLY_ 0x10u
#define D3DLOCK_NOOVERWRITE_ 0x1000u
#define D3DLOCK_DISCARD_ 0x2000u
#define D3DFMT_INDEX16_ 101u

enum {
    D_SCENES,
    D_DRAWS,
    D_DRAWS_OUTSIDE_SCENE,
    D_UP_DRAWS,
    D_UP_BYTES,
    D_VS_CONST_REGS,
    D_PS_CONST_REGS,
    D_VB_LOCKS,
    D_VB_LOCKS_DISCARD,
    D_VB_LOCKS_NOOVERWRITE,
    D_VB_LOCKS_AFTER_USE,
    D_VB_DISCARD_AFTER_USE,
    D_IB_LOCKS,
    D_IB_LOCKS_AFTER_USE,
    D_TEX_LOCKS,
    D_TEX_LOCKS_AFTER_USE,
    D_COUNT
};

static const char *const kDetailNames[D_COUNT] = {
    "scenes",           "draws",          "draws_outside_scene", "up_draws",
    "up_bytes",         "vs_const_regs",  "ps_const_regs",       "vb_locks",
    "vb_locks_discard", "vb_locks_nooverwrite", "vb_locks_after_use",
    "vb_discard_after_use", "ib_locks",   "ib_locks_after_use",  "tex_locks",
    "tex_locks_after_use",
};

enum {
    G_VB_CREATED,
    G_VB_DYNAMIC,
    G_VB_BYTES,
    G_IB_CREATED,
    G_IB_DYNAMIC,
    G_TEX_CREATED,
    G_TEX_RENDERTARGET,
    G_TEX_DYNAMIC,
    G_TEX_DEFAULT_POOL,
    G_USED_SET_FULL,
    G_CLASS_OVERFLOW,
    G_COUNT
};

static const char *const kGlobalNames[G_COUNT] = {
    "vb_created",  "vb_dynamic",       "vb_bytes",      "ib_created",
    "ib_dynamic",  "tex_created",      "tex_rendertarget", "tex_dynamic",
    "tex_default_pool", "used_set_full", "class_overflow",
};

static const char *const kSlotNames[CENSUS_SLOTS] = {
    "QueryInterface", "AddRef", "Release", "TestCooperativeLevel", "GetAvailableTextureMem",
    "ResourceManagerDiscardBytes", "GetDirect3D", "GetDeviceCaps", "GetDisplayMode",
    "GetCreationParameters", "SetCursorProperties", "SetCursorPosition", "ShowCursor",
    "CreateAdditionalSwapChain", "Reset", "Present", "GetBackBuffer", "GetRasterStatus",
    "SetGammaRamp", "GetGammaRamp", "CreateTexture", "CreateVolumeTexture", "CreateCubeTexture",
    "CreateVertexBuffer", "CreateIndexBuffer", "CreateRenderTarget", "CreateDepthStencilSurface",
    "CreateImageSurface", "CopyRects", "UpdateTexture", "GetFrontBuffer", "SetRenderTarget",
    "GetRenderTarget", "GetDepthStencilSurface", "BeginScene", "EndScene", "Clear",
    "SetTransform", "GetTransform", "MultiplyTransform", "SetViewport", "GetViewport",
    "SetMaterial", "GetMaterial", "SetLight", "GetLight", "LightEnable", "GetLightEnable",
    "SetClipPlane", "GetClipPlane", "SetRenderState", "GetRenderState", "BeginStateBlock",
    "EndStateBlock", "ApplyStateBlock", "CaptureStateBlock", "DeleteStateBlock",
    "CreateStateBlock", "SetClipStatus", "GetClipStatus", "GetTexture", "SetTexture",
    "GetTextureStageState", "SetTextureStageState", "ValidateDevice", "GetInfo",
    "SetPaletteEntries", "GetPaletteEntries", "SetCurrentTexturePalette",
    "GetCurrentTexturePalette", "DrawPrimitive", "DrawIndexedPrimitive", "DrawPrimitiveUP",
    "DrawIndexedPrimitiveUP", "ProcessVertices", "CreateVertexShader", "SetVertexShader",
    "GetVertexShader", "DeleteVertexShader", "SetVertexShaderConstant",
    "GetVertexShaderConstant", "GetVertexShaderDeclaration", "GetVertexShaderFunction",
    "SetStreamSource", "GetStreamSource", "SetIndices", "GetIndices", "CreatePixelShader",
    "SetPixelShader", "GetPixelShader", "DeletePixelShader", "SetPixelShaderConstant",
    "GetPixelShaderConstant", "GetPixelShaderFunction", "DrawRectPatch", "DrawTriPatch",
    "DeletePatch",
};

typedef struct StateAggregate {
    uint32_t frames;
    uint64_t sum[CENSUS_SLOTS];
    uint32_t max[CENSUS_SLOTS];
    uint64_t detail_sum[D_COUNT];
    uint32_t detail_max[D_COUNT];
} StateAggregate;

typedef struct ResourceClass {
    void **original;
    void *copy[RES_VTABLE_COPY];
    int kind;
} ResourceClass;

enum { RES_VB = 1, RES_IB = 2, RES_TEX = 3 };

/* Read by the naked forwarders below; keep them plain arrays. */
static uint32_t g_frame_calls[CENSUS_SLOTS];
static void *g_original[CENSUS_SLOTS];

static int g_enabled;
static int g_installed;
static int g_in_scene;
static int g_last_state = -2;
static uint32_t g_frame_id = 1;
static uint32_t g_frames_total;
static uint32_t g_frames_since_write;
static uint32_t g_frame_detail[D_COUNT];
static uint64_t g_globals[G_COUNT];
static StateAggregate g_states[CENSUS_STATES];
static wchar_t g_json_path[MAX_PATH];
static unsigned g_rt_logged;

static void *g_streams[8];
static void *g_indices;
static void *g_textures[8];

#define USED_CAPACITY 8192u
#define USED_PROBES 32u
static void *g_used_key[USED_CAPACITY];
static uint32_t g_used_frame[USED_CAPACITY];

static ResourceClass g_classes[RES_MAX_CLASSES];
static int g_class_count;
static CRITICAL_SECTION g_class_lock;
static int g_class_lock_ready;

/* ---- counting forwarders --------------------------------------------- */

/* Each forwarder bumps its slot's counter and jumps to the original method
 * with the caller's stack untouched, so it works for every signature. */
#define CENSUS_THUNK(n)                                                                       \
    static __declspec(naked) void census_thunk_##n(void)                                     \
    {                                                                                         \
        __asm inc dword ptr [g_frame_calls + 4 * n]                                           \
        __asm jmp dword ptr [g_original + 4 * n]                                              \
    }

/* One forwarder per device slot (0..96). */
CENSUS_THUNK(0)
CENSUS_THUNK(1)
CENSUS_THUNK(2)
CENSUS_THUNK(3)
CENSUS_THUNK(4)
CENSUS_THUNK(5)
CENSUS_THUNK(6)
CENSUS_THUNK(7)
CENSUS_THUNK(8)
CENSUS_THUNK(9)
CENSUS_THUNK(10)
CENSUS_THUNK(11)
CENSUS_THUNK(12)
CENSUS_THUNK(13)
CENSUS_THUNK(14)
CENSUS_THUNK(15)
CENSUS_THUNK(16)
CENSUS_THUNK(17)
CENSUS_THUNK(18)
CENSUS_THUNK(19)
CENSUS_THUNK(20)
CENSUS_THUNK(21)
CENSUS_THUNK(22)
CENSUS_THUNK(23)
CENSUS_THUNK(24)
CENSUS_THUNK(25)
CENSUS_THUNK(26)
CENSUS_THUNK(27)
CENSUS_THUNK(28)
CENSUS_THUNK(29)
CENSUS_THUNK(30)
CENSUS_THUNK(31)
CENSUS_THUNK(32)
CENSUS_THUNK(33)
CENSUS_THUNK(34)
CENSUS_THUNK(35)
CENSUS_THUNK(36)
CENSUS_THUNK(37)
CENSUS_THUNK(38)
CENSUS_THUNK(39)
CENSUS_THUNK(40)
CENSUS_THUNK(41)
CENSUS_THUNK(42)
CENSUS_THUNK(43)
CENSUS_THUNK(44)
CENSUS_THUNK(45)
CENSUS_THUNK(46)
CENSUS_THUNK(47)
CENSUS_THUNK(48)
CENSUS_THUNK(49)
CENSUS_THUNK(50)
CENSUS_THUNK(51)
CENSUS_THUNK(52)
CENSUS_THUNK(53)
CENSUS_THUNK(54)
CENSUS_THUNK(55)
CENSUS_THUNK(56)
CENSUS_THUNK(57)
CENSUS_THUNK(58)
CENSUS_THUNK(59)
CENSUS_THUNK(60)
CENSUS_THUNK(61)
CENSUS_THUNK(62)
CENSUS_THUNK(63)
CENSUS_THUNK(64)
CENSUS_THUNK(65)
CENSUS_THUNK(66)
CENSUS_THUNK(67)
CENSUS_THUNK(68)
CENSUS_THUNK(69)
CENSUS_THUNK(70)
CENSUS_THUNK(71)
CENSUS_THUNK(72)
CENSUS_THUNK(73)
CENSUS_THUNK(74)
CENSUS_THUNK(75)
CENSUS_THUNK(76)
CENSUS_THUNK(77)
CENSUS_THUNK(78)
CENSUS_THUNK(79)
CENSUS_THUNK(80)
CENSUS_THUNK(81)
CENSUS_THUNK(82)
CENSUS_THUNK(83)
CENSUS_THUNK(84)
CENSUS_THUNK(85)
CENSUS_THUNK(86)
CENSUS_THUNK(87)
CENSUS_THUNK(88)
CENSUS_THUNK(89)
CENSUS_THUNK(90)
CENSUS_THUNK(91)
CENSUS_THUNK(92)
CENSUS_THUNK(93)
CENSUS_THUNK(94)
CENSUS_THUNK(95)
CENSUS_THUNK(96)

/* ---- used-resource set ------------------------------------------------ */

static uint32_t used_hash(const void *pointer)
{
    return (uint32_t)((((uintptr_t)pointer) >> 4) * 2654435761u) & (USED_CAPACITY - 1u);
}

static void mark_used(void *pointer)
{
    uint32_t index;

    if (pointer == NULL) {
        return;
    }
    index = used_hash(pointer);
    for (uint32_t probe = 0; probe < USED_PROBES; ++probe) {
        uint32_t slot = (index + probe) & (USED_CAPACITY - 1u);
        if (g_used_key[slot] == pointer || g_used_key[slot] == NULL) {
            g_used_key[slot] = pointer;
            g_used_frame[slot] = g_frame_id;
            return;
        }
    }
    ++g_globals[G_USED_SET_FULL];
}

static int used_this_frame(const void *pointer)
{
    uint32_t index = used_hash(pointer);
    for (uint32_t probe = 0; probe < USED_PROBES; ++probe) {
        uint32_t slot = (index + probe) & (USED_CAPACITY - 1u);
        if (g_used_key[slot] == pointer) {
            return g_used_frame[slot] == g_frame_id;
        }
        if (g_used_key[slot] == NULL) {
            return 0;
        }
    }
    return 0;
}

static void note_draw(int indexed)
{
    ++g_frame_detail[D_DRAWS];
    if (!g_in_scene) {
        ++g_frame_detail[D_DRAWS_OUTSIDE_SCENE];
    }
    for (int i = 0; i < 8; ++i) {
        mark_used(g_streams[i]);
        mark_used(g_textures[i]);
    }
    if (indexed) {
        mark_used(g_indices);
    }
}

static uint32_t vertices_for(DWORD type, UINT primitives)
{
    switch (type) {
    case 1: return primitives;          /* D3DPT_POINTLIST */
    case 2: return primitives * 2u;     /* D3DPT_LINELIST */
    case 3: return primitives + 1u;     /* D3DPT_LINESTRIP */
    case 4: return primitives * 3u;     /* D3DPT_TRIANGLELIST */
    case 5:                             /* D3DPT_TRIANGLESTRIP */
    case 6: return primitives + 2u;     /* D3DPT_TRIANGLEFAN */
    default: return 0;
    }
}

/* ---- resource vtables (Lock / LockRect) -------------------------------- */

static ResourceClass *class_of(void *self)
{
    void **vtable = *(void ***)self;
    for (int i = 0; i < g_class_count; ++i) {
        if ((void **)g_classes[i].copy == vtable) {
            return &g_classes[i];
        }
    }
    return NULL;
}

typedef HRESULT(WINAPI *BufferLockFn)(void *self, UINT offset, UINT size, BYTE **data,
                                      DWORD flags);
typedef HRESULT(WINAPI *TextureLockFn)(void *self, UINT level, void *locked, const RECT *rect,
                                       DWORD flags);

static HRESULT WINAPI hook_vb_lock(void *self, UINT offset, UINT size, BYTE **data, DWORD flags)
{
    ResourceClass *resource = class_of(self);
    int used = used_this_frame(self);
    ++g_frame_detail[D_VB_LOCKS];
    if (flags & D3DLOCK_DISCARD_) {
        ++g_frame_detail[D_VB_LOCKS_DISCARD];
    }
    if (flags & D3DLOCK_NOOVERWRITE_) {
        ++g_frame_detail[D_VB_LOCKS_NOOVERWRITE];
    }
    if (used && !(flags & D3DLOCK_READONLY_)) {
        ++g_frame_detail[D_VB_LOCKS_AFTER_USE];
        if (flags & D3DLOCK_DISCARD_) {
            ++g_frame_detail[D_VB_DISCARD_AFTER_USE];
        }
    }
    if (resource == NULL) {
        return E_FAIL; /* unreachable: only wrapped objects point at a copy */
    }
    return ((BufferLockFn)resource->original[RES_SLOT_BUFFER_LOCK])(self, offset, size, data,
                                                                   flags);
}

static HRESULT WINAPI hook_ib_lock(void *self, UINT offset, UINT size, BYTE **data, DWORD flags)
{
    ResourceClass *resource = class_of(self);
    ++g_frame_detail[D_IB_LOCKS];
    if (used_this_frame(self) && !(flags & D3DLOCK_READONLY_)) {
        ++g_frame_detail[D_IB_LOCKS_AFTER_USE];
    }
    if (resource == NULL) {
        return E_FAIL;
    }
    return ((BufferLockFn)resource->original[RES_SLOT_BUFFER_LOCK])(self, offset, size, data,
                                                                   flags);
}

static HRESULT WINAPI hook_tex_lock(void *self, UINT level, void *locked, const RECT *rect,
                                    DWORD flags)
{
    ResourceClass *resource = class_of(self);
    ++g_frame_detail[D_TEX_LOCKS];
    if (used_this_frame(self) && !(flags & D3DLOCK_READONLY_)) {
        ++g_frame_detail[D_TEX_LOCKS_AFTER_USE];
    }
    if (resource == NULL) {
        return E_FAIL;
    }
    return ((TextureLockFn)resource->original[RES_SLOT_TEXTURE_LOCK_RECT])(self, level, locked,
                                                                          rect, flags);
}

static void wrap_resource(void *object, int kind)
{
    void ***pointer = (void ***)object;
    void **original;
    ResourceClass *resource = NULL;

    if (object == NULL || !g_class_lock_ready) {
        return;
    }
    EnterCriticalSection(&g_class_lock);
    original = *pointer;
    for (int i = 0; i < g_class_count; ++i) {
        if ((void **)g_classes[i].copy == original) {
            LeaveCriticalSection(&g_class_lock);
            return; /* already wrapped */
        }
        if (g_classes[i].original == original && g_classes[i].kind == kind) {
            resource = &g_classes[i];
        }
    }
    if (resource == NULL) {
        if (g_class_count >= RES_MAX_CLASSES) {
            ++g_globals[G_CLASS_OVERFLOW];
            LeaveCriticalSection(&g_class_lock);
            return;
        }
        resource = &g_classes[g_class_count];
        resource->original = original;
        resource->kind = kind;
        memcpy(resource->copy, original, sizeof(resource->copy));
        if (kind == RES_TEX) {
            resource->copy[RES_SLOT_TEXTURE_LOCK_RECT] = (void *)hook_tex_lock;
        } else {
            resource->copy[RES_SLOT_BUFFER_LOCK] =
                kind == RES_VB ? (void *)hook_vb_lock : (void *)hook_ib_lock;
        }
        ++g_class_count;
        log_line(1, "census: resource class %d (kind %d) vtable %p wrapped", g_class_count, kind,
                 (void *)original);
    }
    *pointer = resource->copy;
    LeaveCriticalSection(&g_class_lock);
}

/* ---- typed device forwarders ------------------------------------------ */

typedef HRESULT(WINAPI *CreateTextureFn)(void *self, UINT width, UINT height, UINT levels,
                                         DWORD usage, DWORD format, DWORD pool, void **out);
typedef HRESULT(WINAPI *CreateBufferFn)(void *self, UINT length, DWORD usage, DWORD format,
                                        DWORD pool, void **out);
typedef HRESULT(WINAPI *NoArgFn)(void *self);
typedef HRESULT(WINAPI *SetTextureFn)(void *self, DWORD stage, void *texture);
typedef HRESULT(WINAPI *DrawPrimitiveFn)(void *self, DWORD type, UINT start, UINT count);
typedef HRESULT(WINAPI *DrawIndexedPrimitiveFn)(void *self, DWORD type, UINT min_index,
                                                UINT vertices, UINT start_index, UINT count);
typedef HRESULT(WINAPI *DrawPrimitiveUpFn)(void *self, DWORD type, UINT count, const void *data,
                                           UINT stride);
typedef HRESULT(WINAPI *DrawIndexedPrimitiveUpFn)(void *self, DWORD type, UINT min_index,
                                                  UINT vertices, UINT count, const void *indices,
                                                  DWORD index_format, const void *data,
                                                  UINT stride);
typedef HRESULT(WINAPI *SetConstantFn)(void *self, DWORD reg, const void *data, DWORD count);
typedef HRESULT(WINAPI *SetStreamSourceFn)(void *self, UINT stream, void *buffer, UINT stride);
typedef HRESULT(WINAPI *SetIndicesFn)(void *self, void *buffer, UINT base_vertex);

static HRESULT WINAPI hook_create_texture(void *self, UINT width, UINT height, UINT levels,
                                          DWORD usage, DWORD format, DWORD pool, void **out)
{
    HRESULT result;
    ++g_frame_calls[SLOT_CREATE_TEXTURE];
    result = ((CreateTextureFn)g_original[SLOT_CREATE_TEXTURE])(self, width, height, levels,
                                                                usage, format, pool, out);
    if (SUCCEEDED(result) && out != NULL && *out != NULL) {
        ++g_globals[G_TEX_CREATED];
        if (usage & D3DUSAGE_RENDERTARGET_) {
            ++g_globals[G_TEX_RENDERTARGET];
            if (g_rt_logged < 16u) {
                ++g_rt_logged;
                log_line(0, "census: render-target texture %ux%u levels %u format %lu", width,
                         height, levels, (unsigned long)format);
            }
        }
        if (usage & D3DUSAGE_DYNAMIC_) {
            ++g_globals[G_TEX_DYNAMIC];
        }
        if (pool == 0) {
            ++g_globals[G_TEX_DEFAULT_POOL];
        }
        wrap_resource(*out, RES_TEX);
    }
    return result;
}

static HRESULT WINAPI hook_create_vertex_buffer(void *self, UINT length, DWORD usage, DWORD fvf,
                                                DWORD pool, void **out)
{
    HRESULT result;
    ++g_frame_calls[SLOT_CREATE_VERTEX_BUFFER];
    result = ((CreateBufferFn)g_original[SLOT_CREATE_VERTEX_BUFFER])(self, length, usage, fvf,
                                                                     pool, out);
    if (SUCCEEDED(result) && out != NULL && *out != NULL) {
        ++g_globals[G_VB_CREATED];
        g_globals[G_VB_BYTES] += length;
        if (usage & D3DUSAGE_DYNAMIC_) {
            ++g_globals[G_VB_DYNAMIC];
        }
        wrap_resource(*out, RES_VB);
    }
    return result;
}

static HRESULT WINAPI hook_create_index_buffer(void *self, UINT length, DWORD usage, DWORD format,
                                               DWORD pool, void **out)
{
    HRESULT result;
    ++g_frame_calls[SLOT_CREATE_INDEX_BUFFER];
    result = ((CreateBufferFn)g_original[SLOT_CREATE_INDEX_BUFFER])(self, length, usage, format,
                                                                    pool, out);
    if (SUCCEEDED(result) && out != NULL && *out != NULL) {
        ++g_globals[G_IB_CREATED];
        if (usage & D3DUSAGE_DYNAMIC_) {
            ++g_globals[G_IB_DYNAMIC];
        }
        wrap_resource(*out, RES_IB);
    }
    return result;
}

static HRESULT WINAPI hook_end_scene(void *self)
{
    ++g_frame_calls[SLOT_END_SCENE];
    g_in_scene = 0;
    return ((NoArgFn)g_original[SLOT_END_SCENE])(self);
}

static HRESULT WINAPI hook_set_texture(void *self, DWORD stage, void *texture)
{
    ++g_frame_calls[SLOT_SET_TEXTURE];
    if (stage < 8u) {
        g_textures[stage] = texture;
    }
    return ((SetTextureFn)g_original[SLOT_SET_TEXTURE])(self, stage, texture);
}

static HRESULT WINAPI hook_draw_primitive(void *self, DWORD type, UINT start, UINT count)
{
    ++g_frame_calls[SLOT_DRAW_PRIMITIVE];
    note_draw(0);
    return ((DrawPrimitiveFn)g_original[SLOT_DRAW_PRIMITIVE])(self, type, start, count);
}

static HRESULT WINAPI hook_draw_indexed_primitive(void *self, DWORD type, UINT min_index,
                                                  UINT vertices, UINT start_index, UINT count)
{
    ++g_frame_calls[SLOT_DRAW_INDEXED_PRIMITIVE];
    note_draw(1);
    return ((DrawIndexedPrimitiveFn)g_original[SLOT_DRAW_INDEXED_PRIMITIVE])(
        self, type, min_index, vertices, start_index, count);
}

static HRESULT WINAPI hook_draw_primitive_up(void *self, DWORD type, UINT count, const void *data,
                                             UINT stride)
{
    HRESULT result;
    ++g_frame_calls[SLOT_DRAW_PRIMITIVE_UP];
    ++g_frame_detail[D_UP_DRAWS];
    g_frame_detail[D_UP_BYTES] += vertices_for(type, count) * stride;
    note_draw(0);
    result = ((DrawPrimitiveUpFn)g_original[SLOT_DRAW_PRIMITIVE_UP])(self, type, count, data,
                                                                     stride);
    g_streams[0] = NULL; /* D3D8 unbinds stream 0 after a UP draw */
    return result;
}

static HRESULT WINAPI hook_draw_indexed_primitive_up(void *self, DWORD type, UINT min_index,
                                                     UINT vertices, UINT count,
                                                     const void *indices, DWORD index_format,
                                                     const void *data, UINT stride)
{
    HRESULT result;
    uint32_t index_size = index_format == D3DFMT_INDEX16_ ? 2u : 4u;
    ++g_frame_calls[SLOT_DRAW_INDEXED_PRIMITIVE_UP];
    ++g_frame_detail[D_UP_DRAWS];
    g_frame_detail[D_UP_BYTES] +=
        (min_index + vertices) * stride + vertices_for(type, count) * index_size;
    note_draw(0);
    result = ((DrawIndexedPrimitiveUpFn)g_original[SLOT_DRAW_INDEXED_PRIMITIVE_UP])(
        self, type, min_index, vertices, count, indices, index_format, data, stride);
    g_streams[0] = NULL; /* D3D8 unbinds stream 0 and the indices after a UP draw */
    g_indices = NULL;
    return result;
}

static HRESULT WINAPI hook_set_vertex_shader_constant(void *self, DWORD reg, const void *data,
                                                      DWORD count)
{
    ++g_frame_calls[SLOT_SET_VERTEX_SHADER_CONSTANT];
    g_frame_detail[D_VS_CONST_REGS] += count;
    return ((SetConstantFn)g_original[SLOT_SET_VERTEX_SHADER_CONSTANT])(self, reg, data, count);
}

static HRESULT WINAPI hook_set_pixel_shader_constant(void *self, DWORD reg, const void *data,
                                                     DWORD count)
{
    ++g_frame_calls[SLOT_SET_PIXEL_SHADER_CONSTANT];
    g_frame_detail[D_PS_CONST_REGS] += count;
    return ((SetConstantFn)g_original[SLOT_SET_PIXEL_SHADER_CONSTANT])(self, reg, data, count);
}

static HRESULT WINAPI hook_set_stream_source(void *self, UINT stream, void *buffer, UINT stride)
{
    ++g_frame_calls[SLOT_SET_STREAM_SOURCE];
    if (stream < 8u) {
        g_streams[stream] = buffer;
    }
    return ((SetStreamSourceFn)g_original[SLOT_SET_STREAM_SOURCE])(self, stream, buffer, stride);
}

static HRESULT WINAPI hook_set_indices(void *self, void *buffer, UINT base_vertex)
{
    ++g_frame_calls[SLOT_SET_INDICES];
    g_indices = buffer;
    return ((SetIndicesFn)g_original[SLOT_SET_INDICES])(self, buffer, base_vertex);
}

/* ---- output ------------------------------------------------------------ */

static void write_json(void)
{
    FILE *file = NULL;

    if (g_json_path[0] == L'\0') {
        return;
    }
    if (_wfopen_s(&file, g_json_path, L"w") != 0 || file == NULL) {
        log_warn("census: cannot write %ls", g_json_path);
        return;
    }
    fputs("{\n", file);
    fprintf(file, "  \"tool\": \"sh4-60fps census\",\n  \"version\": \"%s\",\n", SH4_VERSION);
    fprintf(file, "  \"frames\": %u,\n  \"globals\": {", g_frames_total);
    for (int i = 0; i < G_COUNT; ++i) {
        fprintf(file, "%s\"%s\": %llu", i ? ", " : "", kGlobalNames[i],
                (unsigned long long)g_globals[i]);
    }
    fprintf(file, ", \"resource_classes\": %d},\n  \"states\": [\n", g_class_count);
    {
        int first_state = 1;
        for (int s = 0; s < CENSUS_STATES; ++s) {
            const StateAggregate *aggregate = &g_states[s];
            int first = 1;
            if (aggregate->frames == 0) {
                continue;
            }
            fprintf(file, "%s    {\"state\": %d, \"frames\": %u,\n      \"detail\": {",
                    first_state ? "" : ",\n", s == CENSUS_STATES - 1 ? -1 : s, aggregate->frames);
            first_state = 0;
            for (int d = 0; d < D_COUNT; ++d) {
                fprintf(file, "%s\"%s\": [%llu, %u]", d ? ", " : "", kDetailNames[d],
                        (unsigned long long)aggregate->detail_sum[d], aggregate->detail_max[d]);
            }
            fputs("},\n      \"slots\": {", file);
            for (int i = 0; i < CENSUS_SLOTS; ++i) {
                if (aggregate->sum[i] == 0) {
                    continue;
                }
                fprintf(file, "%s\"%s\": [%llu, %u]", first ? "" : ", ", kSlotNames[i],
                        (unsigned long long)aggregate->sum[i], aggregate->max[i]);
                first = 0;
            }
            fputs("}}", file);
        }
    }
    fputs("\n  ],\n  \"note\": \"pairs are [total, max per frame]\"\n}\n", file);
    fflush(file);
    fclose(file);
    log_line(1, "census: wrote %ls (%u frames)", g_json_path, g_frames_total);
}

/* ---- public ------------------------------------------------------------ */

void census_configure(const Sh4Config *config)
{
    g_enabled = config != NULL && config->telemetry_census ? 1 : 0;
    if (g_enabled && !g_class_lock_ready) {
        InitializeCriticalSection(&g_class_lock);
        g_class_lock_ready = 1;
    }
    if (g_enabled) {
        log_line(0, "census: D3D8 call census on (observe only)");
    }
}

int census_enabled(void)
{
    return g_enabled;
}

void census_set_output(const wchar_t *dir, const wchar_t *stamp)
{
    wchar_t name[96];

    g_json_path[0] = L'\0';
    if (!g_enabled || dir == NULL || stamp == NULL) {
        return;
    }
    _snwprintf_s(name, ARRAYSIZE(name), _TRUNCATE, L"census-%s.json", stamp);
    if (!sh4_path_join(g_json_path, dir, name)) {
        g_json_path[0] = L'\0';
        log_warn("census: output path too long; counts go to the log only");
        return;
    }
    log_line(0, "census: output %ls", g_json_path);
}

void census_install(void **device_vtable, void *const *original)
{
    static void *const kThunks[CENSUS_SLOTS] = {
        (void *)census_thunk_0, (void *)census_thunk_1, (void *)census_thunk_2, (void *)census_thunk_3,
        (void *)census_thunk_4, (void *)census_thunk_5, (void *)census_thunk_6, (void *)census_thunk_7,
        (void *)census_thunk_8, (void *)census_thunk_9, (void *)census_thunk_10, (void *)census_thunk_11,
        (void *)census_thunk_12, (void *)census_thunk_13, (void *)census_thunk_14, (void *)census_thunk_15,
        (void *)census_thunk_16, (void *)census_thunk_17, (void *)census_thunk_18, (void *)census_thunk_19,
        (void *)census_thunk_20, (void *)census_thunk_21, (void *)census_thunk_22, (void *)census_thunk_23,
        (void *)census_thunk_24, (void *)census_thunk_25, (void *)census_thunk_26, (void *)census_thunk_27,
        (void *)census_thunk_28, (void *)census_thunk_29, (void *)census_thunk_30, (void *)census_thunk_31,
        (void *)census_thunk_32, (void *)census_thunk_33, (void *)census_thunk_34, (void *)census_thunk_35,
        (void *)census_thunk_36, (void *)census_thunk_37, (void *)census_thunk_38, (void *)census_thunk_39,
        (void *)census_thunk_40, (void *)census_thunk_41, (void *)census_thunk_42, (void *)census_thunk_43,
        (void *)census_thunk_44, (void *)census_thunk_45, (void *)census_thunk_46, (void *)census_thunk_47,
        (void *)census_thunk_48, (void *)census_thunk_49, (void *)census_thunk_50, (void *)census_thunk_51,
        (void *)census_thunk_52, (void *)census_thunk_53, (void *)census_thunk_54, (void *)census_thunk_55,
        (void *)census_thunk_56, (void *)census_thunk_57, (void *)census_thunk_58, (void *)census_thunk_59,
        (void *)census_thunk_60, (void *)census_thunk_61, (void *)census_thunk_62, (void *)census_thunk_63,
        (void *)census_thunk_64, (void *)census_thunk_65, (void *)census_thunk_66, (void *)census_thunk_67,
        (void *)census_thunk_68, (void *)census_thunk_69, (void *)census_thunk_70, (void *)census_thunk_71,
        (void *)census_thunk_72, (void *)census_thunk_73, (void *)census_thunk_74, (void *)census_thunk_75,
        (void *)census_thunk_76, (void *)census_thunk_77, (void *)census_thunk_78, (void *)census_thunk_79,
        (void *)census_thunk_80, (void *)census_thunk_81, (void *)census_thunk_82, (void *)census_thunk_83,
        (void *)census_thunk_84, (void *)census_thunk_85, (void *)census_thunk_86, (void *)census_thunk_87,
        (void *)census_thunk_88, (void *)census_thunk_89, (void *)census_thunk_90, (void *)census_thunk_91,
        (void *)census_thunk_92, (void *)census_thunk_93, (void *)census_thunk_94, (void *)census_thunk_95,
        (void *)census_thunk_96,
    };

    if (!g_enabled || g_installed || device_vtable == NULL || original == NULL) {
        return;
    }
    memcpy(g_original, original, sizeof(g_original));
    for (int i = 0; i < CENSUS_SLOTS; ++i) {
        if (i == SH4_D3DDEVICE_PRESENT || i == SH4_D3DDEVICE_BEGIN_SCENE) {
            continue; /* telemetry.c owns these and reports them to us */
        }
        if (original[i] != NULL) {
            device_vtable[i] = kThunks[i];
        }
    }
    device_vtable[SLOT_CREATE_TEXTURE] = (void *)hook_create_texture;
    device_vtable[SLOT_CREATE_VERTEX_BUFFER] = (void *)hook_create_vertex_buffer;
    device_vtable[SLOT_CREATE_INDEX_BUFFER] = (void *)hook_create_index_buffer;
    device_vtable[SLOT_END_SCENE] = (void *)hook_end_scene;
    device_vtable[SLOT_SET_TEXTURE] = (void *)hook_set_texture;
    device_vtable[SLOT_DRAW_PRIMITIVE] = (void *)hook_draw_primitive;
    device_vtable[SLOT_DRAW_INDEXED_PRIMITIVE] = (void *)hook_draw_indexed_primitive;
    device_vtable[SLOT_DRAW_PRIMITIVE_UP] = (void *)hook_draw_primitive_up;
    device_vtable[SLOT_DRAW_INDEXED_PRIMITIVE_UP] = (void *)hook_draw_indexed_primitive_up;
    device_vtable[SLOT_SET_VERTEX_SHADER_CONSTANT] = (void *)hook_set_vertex_shader_constant;
    device_vtable[SLOT_SET_STREAM_SOURCE] = (void *)hook_set_stream_source;
    device_vtable[SLOT_SET_INDICES] = (void *)hook_set_indices;
    device_vtable[SLOT_SET_PIXEL_SHADER_CONSTANT] = (void *)hook_set_pixel_shader_constant;
    g_installed = 1;
    log_line(0, "census: %d device slots counted", CENSUS_SLOTS);
}

void census_on_begin_scene(void)
{
    if (!g_installed) {
        return;
    }
    ++g_frame_calls[SH4_D3DDEVICE_BEGIN_SCENE];
    ++g_frame_detail[D_SCENES];
    g_in_scene = 1;
}

void census_on_present(int game_state)
{
    StateAggregate *aggregate;
    int index;

    if (!g_installed) {
        return;
    }
    ++g_frame_calls[SH4_D3DDEVICE_PRESENT];
    index = (game_state >= 0 && game_state < CENSUS_STATES - 1) ? game_state : CENSUS_STATES - 1;
    aggregate = &g_states[index];
    ++aggregate->frames;
    for (int i = 0; i < CENSUS_SLOTS; ++i) {
        uint32_t calls = g_frame_calls[i];
        aggregate->sum[i] += calls;
        if (calls > aggregate->max[i]) {
            aggregate->max[i] = calls;
        }
        g_frame_calls[i] = 0;
    }
    for (int d = 0; d < D_COUNT; ++d) {
        uint32_t value = g_frame_detail[d];
        aggregate->detail_sum[d] += value;
        if (value > aggregate->detail_max[d]) {
            aggregate->detail_max[d] = value;
        }
        g_frame_detail[d] = 0;
    }
    ++g_frame_id;
    if (g_frame_id == 0) {
        g_frame_id = 1;
        memset(g_used_frame, 0, sizeof(g_used_frame));
    }
    ++g_frames_total;
    ++g_frames_since_write;
    if (game_state != g_last_state || g_frames_since_write >= CENSUS_WRITE_FRAMES) {
        if (g_last_state != -2) {
            write_json();
        }
        g_last_state = game_state;
        g_frames_since_write = 0;
    }
}

void census_shutdown(void)
{
    if (!g_installed) {
        return;
    }
    write_json();
    for (int s = 0; s < CENSUS_STATES; ++s) {
        const StateAggregate *aggregate = &g_states[s];
        if (aggregate->frames == 0) {
            continue;
        }
        log_line(0,
                 "census: state %d: %u frames, draws/frame avg %.1f max %u, outside scene %llu, "
                 "UP draws %llu, SetRenderTarget %llu, CopyRects %llu, locks after use "
                 "vb %llu ib %llu tex %llu",
                 s == CENSUS_STATES - 1 ? -1 : s, aggregate->frames,
                 (double)aggregate->detail_sum[D_DRAWS] / (double)aggregate->frames,
                 aggregate->detail_max[D_DRAWS],
                 (unsigned long long)aggregate->detail_sum[D_DRAWS_OUTSIDE_SCENE],
                 (unsigned long long)aggregate->detail_sum[D_UP_DRAWS],
                 (unsigned long long)aggregate->sum[31], (unsigned long long)aggregate->sum[28],
                 (unsigned long long)aggregate->detail_sum[D_VB_LOCKS_AFTER_USE],
                 (unsigned long long)aggregate->detail_sum[D_IB_LOCKS_AFTER_USE],
                 (unsigned long long)aggregate->detail_sum[D_TEX_LOCKS_AFTER_USE]);
    }
    log_line(0, "census: closed (%u frames, %d resource classes)", g_frames_total, g_class_count);
    g_installed = 0;
}
