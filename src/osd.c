#include "osd.h"

#include "log.h"

#include <stdint.h>
#include <string.h>
#include <windows.h>

/* IDirect3DDevice8 slots (DirectX 8 SDK d3d8.h method order; see d3d8_api.h). */
#define SLOT_BEGIN_SCENE 34
#define SLOT_END_SCENE 35
#define SLOT_GET_RENDER_TARGET 32
#define SLOT_SET_VIEWPORT 40
#define SLOT_SET_RENDER_STATE 50
#define SLOT_APPLY_STATE_BLOCK 54
#define SLOT_DELETE_STATE_BLOCK 56
#define SLOT_CREATE_STATE_BLOCK 57
#define SLOT_SET_TEXTURE 61
#define SLOT_SET_TEXTURE_STAGE_STATE 63
#define SLOT_DRAW_PRIMITIVE_UP 72
#define SLOT_SET_VERTEX_SHADER 76
#define SLOT_SET_STREAM_SOURCE 83
#define SLOT_GET_STREAM_SOURCE 84
#define SLOT_SET_PIXEL_SHADER 88
#define DEVICE_SLOTS 97

/* IDirect3DSurface8 */
#define SURFACE_RELEASE 2
#define SURFACE_GET_DESC 8

/* d3d8types.h values */
#define RS_ZENABLE 7
#define RS_FILLMODE 8
#define RS_ZWRITEENABLE 14
#define RS_ALPHATESTENABLE 15
#define RS_SRCBLEND 19
#define RS_DESTBLEND 20
#define RS_CULLMODE 22
#define RS_ALPHABLENDENABLE 27
#define RS_FOGENABLE 28
#define RS_SPECULARENABLE 29
#define RS_STENCILENABLE 52
#define RS_LIGHTING 137
#define RS_VERTEXBLEND 151
#define RS_CLIPPLANEENABLE 152
#define RS_COLORWRITEENABLE 168
#define RS_BLENDOP 171
#define FILL_SOLID 3
#define CULL_NONE 1
#define BLEND_SRCALPHA 5
#define BLEND_INVSRCALPHA 6
#define BLENDOP_ADD 1
#define TSS_COLOROP 1
#define TSS_COLORARG1 2
#define TSS_ALPHAOP 4
#define TSS_ALPHAARG1 5
#define TOP_DISABLE 1
#define TOP_SELECTARG1 2
#define TA_DIFFUSE 0
#define SBT_ALL 1
#define PT_TRIANGLELIST 4
#define FVF_XYZRHW_DIFFUSE 0x044u

#define OSD_SHOW_MS 2000u
#define OSD_FADE_MS 400u
#define OSD_MAX_CHARS 63
#define OSD_MAX_QUADS (2 + OSD_MAX_CHARS * 7 * 3) /* box + at most 3 runs per glyph row */

typedef HRESULT(WINAPI *NoArgFn)(void *self);
typedef HRESULT(WINAPI *GetSurfaceFn)(void *self, void **surface);
typedef HRESULT(WINAPI *SetViewportFn)(void *self, const void *viewport);
typedef HRESULT(WINAPI *SetDwordPairFn)(void *self, DWORD a, DWORD b);
typedef HRESULT(WINAPI *SetDwordFn)(void *self, DWORD value);
typedef HRESULT(WINAPI *CreateStateBlockFn)(void *self, DWORD type, DWORD *token);
typedef HRESULT(WINAPI *SetTextureFn)(void *self, DWORD stage, void *texture);
typedef HRESULT(WINAPI *SetTssFn)(void *self, DWORD stage, DWORD type, DWORD value);
typedef HRESULT(WINAPI *DrawPrimitiveUpFn)(void *self, DWORD type, UINT count, const void *data,
                                           UINT stride);
typedef ULONG(WINAPI *ReleaseFn)(void *self);
typedef HRESULT(WINAPI *SetStreamSourceFn)(void *self, UINT stream, void *buffer, UINT stride);
typedef HRESULT(WINAPI *GetStreamSourceFn)(void *self, UINT stream, void **buffer, UINT *stride);
typedef HRESULT(WINAPI *GetDescFn)(void *self, void *desc);

typedef struct SurfaceDesc8 { /* D3DSURFACE_DESC (d3d8types.h) */
    DWORD format;
    DWORD type;
    DWORD usage;
    DWORD pool;
    UINT size;
    DWORD multisample;
    UINT width;
    UINT height;
} SurfaceDesc8;

typedef struct Viewport8 { /* D3DVIEWPORT8 */
    DWORD x;
    DWORD y;
    DWORD width;
    DWORD height;
    float min_z;
    float max_z;
} Viewport8;

typedef struct Vertex {
    float x;
    float y;
    float z;
    float rhw;
    DWORD color;
} Vertex;

/* 5x7 glyphs, one byte per row, bit 4 = leftmost column. Printable ASCII; a
 * character without a glyph is drawn as '?'. */
static const uint8_t kFont[95][7] = {
    ['!' - 32] = {0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04},
    ['\'' - 32] = {0x04, 0x04, 0x08, 0x00, 0x00, 0x00, 0x00},
    ['(' - 32] = {0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02},
    [')' - 32] = {0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08},
    [',' - 32] = {0x00, 0x00, 0x00, 0x00, 0x0C, 0x04, 0x08},
    ['-' - 32] = {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00},
    ['.' - 32] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C},
    ['/' - 32] = {0x00, 0x01, 0x02, 0x04, 0x08, 0x10, 0x00},
    ['0' - 32] = {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E},
    ['1' - 32] = {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E},
    ['2' - 32] = {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F},
    ['3' - 32] = {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E},
    ['4' - 32] = {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02},
    ['5' - 32] = {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E},
    ['6' - 32] = {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E},
    ['7' - 32] = {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},
    ['8' - 32] = {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E},
    ['9' - 32] = {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C},
    [':' - 32] = {0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00},
    [';' - 32] = {0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x04, 0x08},
    ['=' - 32] = {0x00, 0x00, 0x1F, 0x00, 0x1F, 0x00, 0x00},
    ['>' - 32] = {0x08, 0x04, 0x02, 0x01, 0x02, 0x04, 0x08},
    ['?' - 32] = {0x0E, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04},
    ['A' - 32] = {0x0E, 0x11, 0x11, 0x11, 0x1F, 0x11, 0x11},
    ['B' - 32] = {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E},
    ['C' - 32] = {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E},
    ['D' - 32] = {0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C},
    ['E' - 32] = {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F},
    ['F' - 32] = {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10},
    ['G' - 32] = {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F},
    ['H' - 32] = {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11},
    ['I' - 32] = {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E},
    ['J' - 32] = {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C},
    ['K' - 32] = {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11},
    ['L' - 32] = {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F},
    ['M' - 32] = {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11},
    ['N' - 32] = {0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11},
    ['O' - 32] = {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},
    ['P' - 32] = {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10},
    ['Q' - 32] = {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D},
    ['R' - 32] = {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11},
    ['S' - 32] = {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E},
    ['T' - 32] = {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04},
    ['U' - 32] = {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},
    ['V' - 32] = {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04},
    ['W' - 32] = {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A},
    ['X' - 32] = {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11},
    ['Y' - 32] = {0x11, 0x11, 0x11, 0x0A, 0x04, 0x04, 0x04},
    ['Z' - 32] = {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F},
    ['a' - 32] = {0x00, 0x00, 0x0E, 0x01, 0x0F, 0x11, 0x0F},
    ['b' - 32] = {0x10, 0x10, 0x16, 0x19, 0x11, 0x11, 0x1E},
    ['c' - 32] = {0x00, 0x00, 0x0E, 0x10, 0x10, 0x11, 0x0E},
    ['d' - 32] = {0x01, 0x01, 0x0D, 0x13, 0x11, 0x11, 0x0F},
    ['e' - 32] = {0x00, 0x00, 0x0E, 0x11, 0x1F, 0x10, 0x0E},
    ['f' - 32] = {0x06, 0x09, 0x08, 0x1C, 0x08, 0x08, 0x08},
    ['g' - 32] = {0x00, 0x0F, 0x11, 0x11, 0x0F, 0x01, 0x0E},
    ['h' - 32] = {0x10, 0x10, 0x16, 0x19, 0x11, 0x11, 0x11},
    ['i' - 32] = {0x04, 0x00, 0x0C, 0x04, 0x04, 0x04, 0x0E},
    ['j' - 32] = {0x02, 0x00, 0x06, 0x02, 0x02, 0x12, 0x0C},
    ['k' - 32] = {0x10, 0x10, 0x12, 0x14, 0x18, 0x14, 0x12},
    ['l' - 32] = {0x0C, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E},
    ['m' - 32] = {0x00, 0x00, 0x1A, 0x15, 0x15, 0x11, 0x11},
    ['n' - 32] = {0x00, 0x00, 0x16, 0x19, 0x11, 0x11, 0x11},
    ['o' - 32] = {0x00, 0x00, 0x0E, 0x11, 0x11, 0x11, 0x0E},
    ['p' - 32] = {0x00, 0x00, 0x1E, 0x11, 0x1E, 0x10, 0x10},
    ['q' - 32] = {0x00, 0x00, 0x0F, 0x11, 0x0F, 0x01, 0x01},
    ['r' - 32] = {0x00, 0x00, 0x16, 0x19, 0x10, 0x10, 0x10},
    ['s' - 32] = {0x00, 0x00, 0x0E, 0x10, 0x0E, 0x01, 0x1E},
    ['t' - 32] = {0x08, 0x08, 0x1C, 0x08, 0x08, 0x09, 0x06},
    ['u' - 32] = {0x00, 0x00, 0x11, 0x11, 0x11, 0x13, 0x0D},
    ['v' - 32] = {0x00, 0x00, 0x11, 0x11, 0x11, 0x0A, 0x04},
    ['w' - 32] = {0x00, 0x00, 0x11, 0x11, 0x15, 0x15, 0x0A},
    ['x' - 32] = {0x00, 0x00, 0x11, 0x0A, 0x04, 0x0A, 0x11},
    ['y' - 32] = {0x00, 0x11, 0x11, 0x11, 0x0F, 0x01, 0x0E},
    ['z' - 32] = {0x00, 0x00, 0x1F, 0x02, 0x04, 0x08, 0x1F},
};

static int g_enabled;          /* drawing on: [osd] rate or [osd] quicksave */
static int g_rate;
static int g_quicksave;
static void *g_dev[DEVICE_SLOTS];
static int g_have_dev;
static int g_failed;          /* a state block could not be made: drawing is off for the run */
static SRWLOCK g_lock = SRWLOCK_INIT;
static char g_text[OSD_MAX_CHARS + 1];
static int g_warn;
static ULONGLONG g_shown_at;  /* GetTickCount64 when the text was set; 0 = nothing to show */
static Vertex g_vertices[OSD_MAX_QUADS * 6];

void osd_configure(int rate, int quicksave)
{
    g_rate = rate ? 1 : 0;
    g_quicksave = quicksave ? 1 : 0;
    g_enabled = g_rate || g_quicksave;
    if (g_rate) {
        log_line(0, "osd: rate key message on (%u ms, top right)", OSD_SHOW_MS);
    }
    if (g_quicksave) {
        log_line(0, "osd: quick save key message on (%u ms, top right)", OSD_SHOW_MS);
    }
}

int osd_enabled(void)
{
    return g_enabled;
}

void osd_install(void **original_vtable)
{
    if (!g_enabled || original_vtable == NULL) {
        return;
    }
    memcpy(g_dev, original_vtable, sizeof(g_dev));
    g_have_dev = 1;
}

static void show(const char *text, int warn)
{
    if (!g_enabled || text == NULL) {
        return;
    }
    AcquireSRWLockExclusive(&g_lock);
    strncpy_s(g_text, sizeof(g_text), text, _TRUNCATE);
    g_warn = warn;
    g_shown_at = GetTickCount64();
    ReleaseSRWLockExclusive(&g_lock);
}

void osd_show(const char *text, int warn)
{
    if (g_rate) {
        show(text, warn);
    }
}

void osd_show_quicksave(const char *text, int warn)
{
    if (g_quicksave) {
        show(text, warn);
    }
}

static const uint8_t *glyph(char c)
{
    static const uint8_t kBlank[7] = {0};
    unsigned char u = (unsigned char)c;
    if (u == ' ') {
        return kBlank;
    }
    if (u > 32 && u < 127) {
        const uint8_t *g = kFont[u - 32];
        if (g[0] | g[1] | g[2] | g[3] | g[4] | g[5] | g[6]) {
            return g;
        }
    }
    return kFont['?' - 32];
}

static int add_quad(int n, float x0, float y0, float x1, float y1, DWORD color)
{
    Vertex *v;
    if (n >= OSD_MAX_QUADS) {
        return n;
    }
    /* -0.5: D3D8 pixel centres, so a quad covers whole pixels. */
    x0 -= 0.5f;
    y0 -= 0.5f;
    x1 -= 0.5f;
    y1 -= 0.5f;
    v = &g_vertices[n * 6];
    v[0] = (Vertex){x0, y0, 0.0f, 1.0f, color};
    v[1] = (Vertex){x1, y0, 0.0f, 1.0f, color};
    v[2] = (Vertex){x0, y1, 0.0f, 1.0f, color};
    v[3] = (Vertex){x1, y0, 0.0f, 1.0f, color};
    v[4] = (Vertex){x1, y1, 0.0f, 1.0f, color};
    v[5] = (Vertex){x0, y1, 0.0f, 1.0f, color};
    return n + 1;
}

static DWORD with_alpha(DWORD rgb, unsigned alpha)
{
    return (DWORD)(alpha << 24) | (rgb & 0x00FFFFFFu);
}

/* Builds the box and the text; returns the quad count. */
static int build(const char *text, int warn, unsigned alpha, UINT width, UINT height)
{
    int len = (int)strlen(text);
    int scale = (int)(height / 270u);
    int n = 0;
    float x;
    float y;
    float s;
    float pad;
    float box_w;
    float box_h;
    DWORD text_color = with_alpha(warn ? 0xFFC040u : 0xFFFFFFu, alpha);

    if (scale < 2) {
        scale = 2;
    }
    s = (float)scale;
    pad = 3.0f * s;
    box_w = (float)(len * 6 - 1) * s + 2.0f * pad;
    box_h = 7.0f * s + 2.0f * pad;
    x = (float)width - box_w - 8.0f * s; /* top right */
    y = 8.0f * s;
    if (x < 0.0f) {
        x = 0.0f;
    }
    n = add_quad(n, x, y, x + box_w, y + box_h, with_alpha(0x000000u, alpha * 0xA0u / 0xFFu));
    x += pad;
    y += pad;
    for (int i = 0; i < len; ++i) {
        const uint8_t *g = glyph(text[i]);
        float cx = x + (float)(i * 6) * s;
        for (int row = 0; row < 7; ++row) {
            int col = 0;
            while (col < 5) {
                int start;
                if ((g[row] & (0x10 >> col)) == 0) {
                    ++col;
                    continue;
                }
                start = col;
                while (col < 5 && (g[row] & (0x10 >> col)) != 0) {
                    ++col;
                }
                n = add_quad(n, cx + (float)start * s, y + (float)row * s, cx + (float)col * s,
                             y + (float)(row + 1) * s, text_color);
            }
        }
    }
    return n;
}

static void set_rs(void *device, DWORD state, DWORD value)
{
    ((SetDwordPairFn)g_dev[SLOT_SET_RENDER_STATE])(device, state, value);
}

static void set_tss(void *device, DWORD stage, DWORD type, DWORD value)
{
    ((SetTssFn)g_dev[SLOT_SET_TEXTURE_STAGE_STATE])(device, stage, type, value);
}

/* The size of the current render target, which Present is about to show. */
static int target_size(void *device, UINT *width, UINT *height)
{
    void *surface = NULL;
    SurfaceDesc8 desc;
    void **vtable;
    HRESULT hr = ((GetSurfaceFn)g_dev[SLOT_GET_RENDER_TARGET])(device, &surface);
    if (FAILED(hr) || surface == NULL) {
        return 0;
    }
    vtable = *(void ***)surface;
    memset(&desc, 0, sizeof(desc));
    hr = ((GetDescFn)vtable[SURFACE_GET_DESC])(surface, &desc);
    ((ReleaseFn)vtable[SURFACE_RELEASE])(surface);
    if (FAILED(hr) || desc.width == 0 || desc.height == 0) {
        return 0;
    }
    *width = desc.width;
    *height = desc.height;
    return 1;
}

static void release_stream(void *buffer)
{
    if (buffer != NULL) {
        ((ReleaseFn)(*(void ***)buffer)[SURFACE_RELEASE])(buffer); /* IUnknown::Release, slot 2 */
    }
}

void osd_draw(void *device)
{
    char text[OSD_MAX_CHARS + 1];
    int warn;
    ULONGLONG shown_at;
    ULONGLONG age;
    unsigned alpha;
    UINT width = 0;
    UINT height = 0;
    DWORD block = 0;
    Viewport8 viewport;
    int quads;
    void *stream = NULL;
    UINT stride = 0;
    HRESULT hr;

    if (!g_enabled || !g_have_dev || g_failed || device == NULL) {
        return;
    }
    AcquireSRWLockShared(&g_lock);
    shown_at = g_shown_at;
    warn = g_warn;
    memcpy(text, g_text, sizeof(text));
    ReleaseSRWLockShared(&g_lock);
    if (shown_at == 0) {
        return;
    }
    age = GetTickCount64() - shown_at;
    if (age >= OSD_SHOW_MS) {
        return;
    }
    alpha = 0xFFu;
    if (age > OSD_SHOW_MS - OSD_FADE_MS) {
        alpha = (unsigned)((OSD_SHOW_MS - age) * 0xFFu / OSD_FADE_MS);
    }
    if (text[0] == '\0' || !target_size(device, &width, &height)) {
        return;
    }

    /* Capture everything the game set, draw, put it back. DrawPrimitiveUP
     * clears stream 0, so that one is kept by hand as well. */
    if (FAILED(((GetStreamSourceFn)g_dev[SLOT_GET_STREAM_SOURCE])(device, 0, &stream, &stride))) {
        stream = NULL;
    }
    hr = ((CreateStateBlockFn)g_dev[SLOT_CREATE_STATE_BLOCK])(device, SBT_ALL, &block);
    if (FAILED(hr)) {
        g_failed = 1;
        log_warn("osd: CreateStateBlock failed (0x%08lX); on-screen messages off for this run",
                 (unsigned long)hr);
        release_stream(stream);
        return;
    }
    if (FAILED(((NoArgFn)g_dev[SLOT_BEGIN_SCENE])(device))) {
        ((SetDwordFn)g_dev[SLOT_DELETE_STATE_BLOCK])(device, block);
        release_stream(stream);
        return;
    }

    viewport.x = 0;
    viewport.y = 0;
    viewport.width = width;
    viewport.height = height;
    viewport.min_z = 0.0f;
    viewport.max_z = 1.0f;
    ((SetViewportFn)g_dev[SLOT_SET_VIEWPORT])(device, &viewport);
    ((SetDwordFn)g_dev[SLOT_SET_VERTEX_SHADER])(device, FVF_XYZRHW_DIFFUSE);
    ((SetDwordFn)g_dev[SLOT_SET_PIXEL_SHADER])(device, 0);
    ((SetTextureFn)g_dev[SLOT_SET_TEXTURE])(device, 0, NULL);
    set_rs(device, RS_ZENABLE, 0);
    set_rs(device, RS_ZWRITEENABLE, 0);
    set_rs(device, RS_FILLMODE, FILL_SOLID);
    set_rs(device, RS_CULLMODE, CULL_NONE);
    set_rs(device, RS_LIGHTING, 0);
    set_rs(device, RS_FOGENABLE, 0);
    set_rs(device, RS_SPECULARENABLE, 0);
    set_rs(device, RS_STENCILENABLE, 0);
    set_rs(device, RS_ALPHATESTENABLE, 0);
    set_rs(device, RS_VERTEXBLEND, 0);
    set_rs(device, RS_CLIPPLANEENABLE, 0);
    set_rs(device, RS_COLORWRITEENABLE, 0xF);
    set_rs(device, RS_ALPHABLENDENABLE, 1);
    set_rs(device, RS_BLENDOP, BLENDOP_ADD);
    set_rs(device, RS_SRCBLEND, BLEND_SRCALPHA);
    set_rs(device, RS_DESTBLEND, BLEND_INVSRCALPHA);
    set_tss(device, 0, TSS_COLOROP, TOP_SELECTARG1);
    set_tss(device, 0, TSS_COLORARG1, TA_DIFFUSE);
    set_tss(device, 0, TSS_ALPHAOP, TOP_SELECTARG1);
    set_tss(device, 0, TSS_ALPHAARG1, TA_DIFFUSE);
    set_tss(device, 1, TSS_COLOROP, TOP_DISABLE);
    set_tss(device, 1, TSS_ALPHAOP, TOP_DISABLE);

    quads = build(text, warn, alpha, width, height);
    ((DrawPrimitiveUpFn)g_dev[SLOT_DRAW_PRIMITIVE_UP])(device, PT_TRIANGLELIST, (UINT)quads * 2u,
                                                        g_vertices, (UINT)sizeof(Vertex));

    ((NoArgFn)g_dev[SLOT_END_SCENE])(device);
    ((SetDwordFn)g_dev[SLOT_APPLY_STATE_BLOCK])(device, block);
    ((SetDwordFn)g_dev[SLOT_DELETE_STATE_BLOCK])(device, block);
    if (stream != NULL) {
        ((SetStreamSourceFn)g_dev[SLOT_SET_STREAM_SOURCE])(device, 0, stream, stride);
    }
    release_stream(stream);
}
