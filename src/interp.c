#include "interp.h"

#include "log.h"

#include <math.h>
#include <stdint.h>
#include <string.h>
#include <windows.h>

/* The loop reads this dword at 0x4150E2 and 0x4150F9; nonzero skips the
 * 0x42D1A0 update and the 0x4EFBC0 frame update. The exe has no writer, so it
 * is a safe external lever (docs/re/BINARY-MAP.md, item 07). */
#define SH4_VA_SKIP_UPDATE 0x00ED576Cu
#define SH4_VA_VIEW 0x00F8D590u
#define SH4_VA_PROJECTION 0x00F8D510u
#define SH4_VA_COMBINED 0x00F8D5D0u

/* Half a tick at 60 presents / 30 updates. A camera cut snaps instead. */
#define INTERP_ALPHA 0.5f
#define INTERP_CUT_DISTANCE 1.0f
#define INTERP_CUT_ANGLE 0.6f   /* radians, about 34 degrees */

static int g_enabled;
static int g_blend_enabled;
static uint32_t g_presents;
static float g_previous_view[16];
static int g_have_previous;
static int g_blends;
static unsigned g_snaps;
static int g_logged_motion;
static int g_checked_combined;
static float g_max_distance;
static float g_max_angle;

static void write_u32(uint32_t address, uint32_t value)
{
    *(volatile uint32_t *)(uintptr_t)address = value;
}

static void read_matrix(uint32_t address, float out[16])
{
    memcpy(out, (const void *)(uintptr_t)address, sizeof(float) * 16u);
}

static void write_matrix(uint32_t address, const float in[16])
{
    memcpy((void *)(uintptr_t)address, in, sizeof(float) * 16u);
}

static void matrix_multiply(const float a[16], const float b[16], float out[16])
{
    float result[16];
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                sum += a[row * 4 + k] * b[k * 4 + column];
            }
            result[row * 4 + column] = sum;
        }
    }
    memcpy(out, result, sizeof(result));
}

static void quaternion_from_matrix(const float m[16], float q[4])
{
    float trace = m[0] + m[5] + m[10];
    if (trace > 0.0f) {
        float s = sqrtf(trace + 1.0f) * 2.0f;
        q[3] = 0.25f * s;
        q[0] = (m[9] - m[6]) / s;
        q[1] = (m[2] - m[8]) / s;
        q[2] = (m[4] - m[1]) / s;
    } else if (m[0] > m[5] && m[0] > m[10]) {
        float s = sqrtf(1.0f + m[0] - m[5] - m[10]) * 2.0f;
        q[3] = (m[9] - m[6]) / s;
        q[0] = 0.25f * s;
        q[1] = (m[1] + m[4]) / s;
        q[2] = (m[2] + m[8]) / s;
    } else if (m[5] > m[10]) {
        float s = sqrtf(1.0f + m[5] - m[0] - m[10]) * 2.0f;
        q[3] = (m[2] - m[8]) / s;
        q[0] = (m[1] + m[4]) / s;
        q[1] = 0.25f * s;
        q[2] = (m[6] + m[9]) / s;
    } else {
        float s = sqrtf(1.0f + m[10] - m[0] - m[5]) * 2.0f;
        q[3] = (m[4] - m[1]) / s;
        q[0] = (m[2] + m[8]) / s;
        q[1] = (m[6] + m[9]) / s;
        q[2] = 0.25f * s;
    }

    {
        float length = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
        if (length > 0.0f) {
            q[0] /= length;
            q[1] /= length;
            q[2] /= length;
            q[3] /= length;
        }
    }
}

static void matrix_from_quaternion(const float q[4], float m[16])
{
    float x = q[0];
    float y = q[1];
    float z = q[2];
    float w = q[3];

    m[0] = 1.0f - 2.0f * (y * y + z * z);
    m[1] = 2.0f * (x * y - z * w);
    m[2] = 2.0f * (x * z + y * w);
    m[3] = 0.0f;
    m[4] = 2.0f * (x * y + z * w);
    m[5] = 1.0f - 2.0f * (x * x + z * z);
    m[6] = 2.0f * (y * z - x * w);
    m[7] = 0.0f;
    m[8] = 2.0f * (x * z - y * w);
    m[9] = 2.0f * (y * z + x * w);
    m[10] = 1.0f - 2.0f * (x * x + y * y);
    m[11] = 0.0f;
    m[12] = 0.0f;
    m[13] = 0.0f;
    m[14] = 0.0f;
    m[15] = 1.0f;
}

static int view_is_valid(const float view[16])
{
    /* The camera setup has not run before graphics init: the matrix is zero. */
    return fabsf(view[15]) > 0.5f || fabsf(view[0]) + fabsf(view[5]) + fabsf(view[10]) > 0.5f;
}

void interp_configure(const Sh4Config *config)
{
    g_enabled = 0;
    g_blend_enabled = 0;
    g_presents = 0;
    g_have_previous = 0;
    g_blends = 0;
    g_snaps = 0;
    g_logged_motion = 0;
    g_checked_combined = 0;
    g_max_distance = 0.0f;
    g_max_angle = 0.0f;

    if (config == NULL || (config->interp_camera != 1 && config->interp_camera != 2)) {
        return;
    }
    if (!config->core_enabled) {
        log_warn("interp: camera=1/2 needs core.enabled=1; disabled");
        return;
    }
    if (config->present_fps != 60) {
        log_warn("interp: camera=1/2 needs present_fps=60; disabled");
        return;
    }
    if (config->match_dt != 0) {
        log_warn("interp: camera=1/2 needs match_dt=0 (the simulation dt stays 1/30); disabled");
        return;
    }
    if (config->experimental != 1) {
        log_warn("interp: camera=1/2 needs experimental=1; disabled");
        return;
    }

    /* The game's own flag, written only when the prototype runs: with [interp] off the
     * DLL touches no game memory here (it may not be the supported build). */
    write_u32(SH4_VA_SKIP_UPDATE, 0);
    g_enabled = 1;
    g_blend_enabled = config->interp_camera == 1;
    if (g_blend_enabled) {
        log_line(0, "interp: camera half-tick blend enabled (60 presents, 30 updates)");
        log_line(0, "interp: cut threshold %.2f units / %.2f rad; flag 0x%08X toggled per Present",
                 INTERP_CUT_DISTANCE, INTERP_CUT_ANGLE, SH4_VA_SKIP_UPDATE);
    } else {
        log_line(0, "interp: camera split-only control (60 presents, 30 updates, no blend)");
    }
}

void interp_on_begin_scene(void)
{
    float current[16];
    float blended[16];

    if (!g_enabled) {
        return;
    }
    read_matrix(SH4_VA_VIEW, current);
    if (!g_blend_enabled) {
        /* Split-only control: trace the view the game presents with, so the
         * alternating matrices seen in the first run can be identified. */
        if ((g_presents % 30u) == 0u) {
            log_line(1, "interp: view t=(%.2f,%.2f,%.2f) r=(%.2f,%.2f,%.2f)", current[12],
                     current[13], current[14], current[0], current[1], current[2]);
        }
        return;
    }
    if (!view_is_valid(current)) {
        g_have_previous = 0;
        return;
    }

    if (g_have_previous) {
        float q0[4];
        float q1[4];
        float dot;
        float angle;
        float dx;
        float dy;
        float dz;
        float distance;

        quaternion_from_matrix(g_previous_view, q0);
        quaternion_from_matrix(current, q1);
        dot = q0[0] * q1[0] + q0[1] * q1[1] + q0[2] * q1[2] + q0[3] * q1[3];
        if (dot < 0.0f) {
            q1[0] = -q1[0];
            q1[1] = -q1[1];
            q1[2] = -q1[2];
            q1[3] = -q1[3];
            dot = -dot;
        }
        angle = 2.0f * acosf(fminf(1.0f, fmaxf(-1.0f, dot)));
        dx = current[12] - g_previous_view[12];
        dy = current[13] - g_previous_view[13];
        dz = current[14] - g_previous_view[14];
        distance = sqrtf(dx * dx + dy * dy + dz * dz);
        if (distance > g_max_distance) {
            g_max_distance = distance;
        }
        if (angle > g_max_angle) {
            g_max_angle = angle;
        }
        if (!g_logged_motion && (distance > 0.01f || angle > 0.01f)) {
            log_line(1, "interp: first moving camera blend (distance=%.3f angle=%.3f)", distance,
                     angle);
            g_logged_motion = 1;
        }

        if (distance > INTERP_CUT_DISTANCE || angle > INTERP_CUT_ANGLE) {
            memcpy(blended, current, sizeof(blended));
            ++g_snaps;
            log_line(1, "interp: camera snap (distance=%.2f angle=%.2f)", distance, angle);
        } else {
            float q[4];
            q[0] = q0[0] + (q1[0] - q0[0]) * INTERP_ALPHA;
            q[1] = q0[1] + (q1[1] - q0[1]) * INTERP_ALPHA;
            q[2] = q0[2] + (q1[2] - q0[2]) * INTERP_ALPHA;
            q[3] = q0[3] + (q1[3] - q0[3]) * INTERP_ALPHA;
            {
                float length = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
                if (length > 0.0f) {
                    q[0] /= length;
                    q[1] /= length;
                    q[2] /= length;
                    q[3] /= length;
                }
            }
            matrix_from_quaternion(q, blended);
            blended[12] = g_previous_view[12] + (current[12] - g_previous_view[12]) * INTERP_ALPHA;
            blended[13] = g_previous_view[13] + (current[13] - g_previous_view[13]) * INTERP_ALPHA;
            blended[14] = g_previous_view[14] + (current[14] - g_previous_view[14]) * INTERP_ALPHA;
            blended[15] = 1.0f;
        }

        {
            float projection[16];
            float combined[16];
            read_matrix(SH4_VA_PROJECTION, projection);
            if (!g_checked_combined) {
                float expected[16];
                float actual[16];
                float max_diff = 0.0f;
                matrix_multiply(projection, current, expected);
                read_matrix(SH4_VA_COMBINED, actual);
                for (int i = 0; i < 16; ++i) {
                    float diff = fabsf(expected[i] - actual[i]);
                    if (diff > max_diff) {
                        max_diff = diff;
                    }
                }
                log_line(1, "interp: combined matrix check max diff %.6f", max_diff);
                g_checked_combined = 1;
            }
            matrix_multiply(projection, blended, combined);
            write_matrix(SH4_VA_VIEW, blended);
            write_matrix(SH4_VA_COMBINED, combined);
        }
        ++g_blends;
    }

    memcpy(g_previous_view, current, sizeof(g_previous_view));
    g_have_previous = 1;
}

void interp_on_present(void)
{
    if (!g_enabled) {
        return;
    }
    ++g_presents;
    write_u32(SH4_VA_SKIP_UPDATE, (g_presents & 1u) ? 1u : 0u);
    if (g_presents == 60) {
        log_line(0, "interp: 60 presents, about 30 updates (skip flag alternating)");
    }
}

void interp_shutdown(void)
{
    if (!g_enabled) {
        return;
    }
    write_u32(SH4_VA_SKIP_UPDATE, 0);
    log_line(0, "interp: closed (%d blends, %u snaps, max distance %.2f, max angle %.2f)", g_blends,
             g_snaps, g_max_distance, g_max_angle);
    g_enabled = 0;
}
