#include "patch.h"
#include "sitehits.h"

#include "log.h"
#include "quicksave.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>

typedef struct AppliedSite {
    uint8_t *address;
    uint8_t original[SH4_SITE_MAX_WIDTH];
    uint8_t width;
} AppliedSite;

static AppliedSite g_applied[SH4_SITE_COUNT];
static int g_applied_count;

/* DLL-owned constants for operand sites; they live as long as the DLL. Each
 * is the stock 30 Hz value scaled to the tick rate. */
#define SH4_PI 3.14159265358979323846
/* [tick] scene_speed: frames per tick of the cutscene motion player, 30 / the
 * current rate; read by 0x560A6E instead of 0x012E7C50 and updated on every
 * rate switch (patch_rate_changed). [tick] dog_motion reads it too, in place of
 * the 1.0 at 0x5B729C in the dog mover (0x48CFC2, 0x48D21E). */
static volatile float g_scene_step = 1.0f;
static volatile float g_eye_pulse_step; /* pi/12 per tick at 30 Hz (0x4F4D4F) */
static volatile float g_hp_status_step; /* pi/32 (0x50E14E) */
static volatile float g_hp_low_step;    /* pi/8  (0x50E1A9) */
static volatile float g_hp_mid_step;    /* pi/12 (0x50E206) */
static volatile float g_turn_step_15;   /* 1/15 (0x52D865, mover B) */
static volatile float g_turn_step_30;   /* 1/30 (0x5345AB, 0x534649) */
static volatile float g_title_pulse_step; /* pi/30 (0x5289AA, title menu pulse) */
/* Peephole look (0x508930, 0x508BC0): offset = (offset + input * gain) * 0.9
 * per tick. With n = rate/30 ticks per stock tick, decay d = 0.9^(1/n) and
 * gain g' = 9 g (1 - d) / d give the same offset after n ticks as one stock
 * tick (exact at 30 Hz: d = 0.9, g' = g). */
static volatile float g_peep_gain;     /* 0.015 at 30 Hz */
static volatile float g_peep_gain_v;   /* 0.0075 at 30 Hz */
static volatile float g_peep_decay;    /* 0.9 at 30 Hz */
/* Mouse counts of one tick to a stick value (0x5BD6D4 = 1/24): x rate/30 so a
 * tick's value matches stock when a tick holds 30/rate of the counts. */
static volatile float g_mouse_scale;   /* 1/24 at 30 Hz */
static volatile float g_mouse_scale_neg; /* -1/24 at 30 Hz (the 1.0.0.1 mouse Y cave) */
static volatile float g_fp_pitch_step; /* 0.1 at 30 Hz (first-person pitch per tick) */
/* [tick] move: the forward input p[0] (0x010A1A00) is a per-tick step (stick * 30 / fps), so
 * thresholds on it and the fixed weapon-ready step follow the rate
 * (docs/validation/09-stance-2026-11-30.md). */
static volatile float g_move_gate_09; /* 0.9 at 30 Hz */
static volatile float g_move_gate_02; /* 0.2 at 30 Hz */
static volatile float g_stance_step;  /* 9.099999 at 30 Hz */
/* [tick] knock: a knock on the room-302 window (0x54C190 state 3) sets
 * 0x010A57D0 to 1 for the tick of the click, and the window overlay 0x54C690
 * draws 30 units lower while it is 1: a one-tick jolt, 33 ms at 30 Hz but
 * 17 ms at 60 Hz. The overlay reads g_knock_shown instead, which holds each
 * jolt for rate/30 ticks (docs/validation/10-knock-2026-12-01.md). */
static volatile LONG g_knock_hold = 1;  /* ticks per jolt: rate / 30 */
/* [tick] anim_step: clip steps (work+0x38) are set from 0xED57DC = 7680/fps
 * when a clip starts and kept; a loop started during a 30 Hz load or menu
 * kept 256 and ran 2x at 60 (the subway escalator). The four timebase reads
 * read this constant instead, so every step is in stock 30 Hz units, and
 * the steppers advance by step x 30/rate (docs/validation/10-anim-step-2026-12-01.md). */
static volatile LONG g_anim_base = 256;
static volatile LONG g_knock_left;
static volatile LONG g_knock_shown;

/* Clip frames (0x417FD0, playhead / 256) are 1/30 s at every tick rate once
 * the animation timebase follows the rate, so the player-action code that
 * multiplies them with 1/fps (0x55AE60) gets this instead. 0x55AE60 only
 * touches ST0 (FILD; FDIVR; RET) and its callers may rely on that, so the
 * replacement is a naked FLD; RET that changes nothing else either. */
static float g_clip_seconds_per_frame = 1.0f / 30.0f;

static __declspec(naked) void clip_seconds_per_frame(void)
{
    __asm {
        fld dword ptr [g_clip_seconds_per_frame]
        ret
    }
}

/* Title ash particles (0x52A4D0, docs/re/TITLE-MENU.md): the simulation
 * steps once per call with no dt, so the DLL calls it 30 times per second at
 * any tick rate. Integer accumulator, so 60/120 Hz are exact. 0x52A4D0 takes
 * no arguments; this is an ordinary cdecl function that preserves EBX, ESI,
 * EDI and EBP like the original. */
typedef void (__cdecl *GameVoidFn)(void);
static int g_particle_rate = 30;
static int g_particle_acc;

static void __cdecl title_particles_fenced(void)
{
    GameVoidFn step = (GameVoidFn)(uintptr_t)0x0052A4D0u;
    g_particle_acc += 30;
    while (g_particle_acc >= g_particle_rate) {
        g_particle_acc -= g_particle_rate;
        step();
    }
}

/* fps as the fenced simulation sees it: 30 steps per second. 0x55AE50 is
 * MOV EAX,[fps]; RET, so the stub touches EAX only. */
static __declspec(naked) void title_particle_fps(void)
{
    __asm {
        mov eax, 30
        ret
    }
}

/* Replaces CALL 0x55A0C0 (returns the 512-unit screen width) at the top of the
 * window overlay 0x54C690, which runs once per tick while the window view is
 * drawn; updates the held jolt, then continues in the original. Touches EAX and
 * the flags only, as the original does. */
static __declspec(naked) void knock_width(void)
{
    __asm {
        mov eax, dword ptr ds:[0x010A57D0]
        test eax, eax
        jz held
        mov eax, g_knock_hold
        mov g_knock_left, eax
    held:
        xor eax, eax
        cmp g_knock_left, eax
        jle store
        dec g_knock_left
        inc eax
    store:
        mov g_knock_shown, eax
        mov eax, 0x0055A0C0
        jmp eax
    }
}

/* [fixes] candle: replaces CALL 0x417F50 (clip frame of Henry's clip) at
 * 0x540245 in the place-candle action 0x540110. That action places the candle
 * when the frame equals 28, frees the candle held in the hand and clears
 * 0x010A40B0. At 60 Hz a clip frame lasts two ticks, so the next tick matched
 * again and passed the cleared pointer to 0x55C3B0, which read [0 + 0xE0].
 * Once the hand candle is gone, report no frame so the match happens once. */
typedef int(__cdecl *Sh4ClipFrameFn)(void *clip);
static int __cdecl candle_place_frame(void *clip)
{
    if (*(void *volatile *)(uintptr_t)0x010A40B0u == NULL) {
        return -1;
    }
    return ((Sh4ClipFrameFn)(uintptr_t)0x00417F50u)(clip);
}

/* [fixes] load_memory: the end of a game (0x414A00: quit to the title, and
 * again as a save is loaded) frees the world's heap and then allocates the
 * model node pool (0x580 nodes of 0x70 bytes) and the link pool (0xA0 x 0x50)
 * once more, above the ones it has and never frees: 333 KB per quit and load.
 * Replaces its two CALL 0x552000 (allocate). The pool in use is retired and
 * handed out again on the next call, so there are two blocks of each and no
 * more. Two and not one: during the teardown a pointer into the last world's
 * pool still points at a block nobody uses, as in the stock game. The blocks
 * stay below every heap mark the game frees back to, because each was taken
 * while no mark was set. The callers' 0x419840/0x419A30 clear the block. */
#define VA_HEAP_BASE 0x011B6000u
#define VA_HEAP_TOP 0x011B6004u
typedef void *(__cdecl *Sh4HeapAllocFn)(uint32_t size);
static void *pool_next(void **retired, uint32_t base_va, uint32_t count_va, uint32_t item, uint32_t size,
                       const char *name)
{
    uint32_t current = *(volatile uint32_t *)(uintptr_t)base_va;
    uint32_t count = *(volatile uint32_t *)(uintptr_t)count_va;
    uint32_t bottom = *(volatile uint32_t *)(uintptr_t)VA_HEAP_BASE;
    uint32_t top = *(volatile uint32_t *)(uintptr_t)VA_HEAP_TOP;
    uint32_t spare = (uint32_t)(uintptr_t)*retired;
    void *block;
    if (spare != 0 && spare != current && spare >= bottom && spare < top && size <= top - spare) {
        block = (void *)(uintptr_t)spare;
    } else {
        block = ((Sh4HeapAllocFn)(uintptr_t)0x00552000u)(size);
    }
    /* Keep the block being replaced only when it is one of these allocations. */
    *retired = (current != 0 && count * item == size) ? (void *)(uintptr_t)current : NULL;
    log_line(0, "load_memory: %s pool 0x%08X %s (was 0x%08X), game heap %u KB", name,
             (unsigned)(uintptr_t)block, (uintptr_t)block == spare && spare != 0 ? "reused" : "allocated",
             (unsigned)current, (*(volatile uint32_t *)(uintptr_t)VA_HEAP_TOP - bottom) / 1024u);
    return block;
}

static void *__cdecl load_node_pool(uint32_t size)
{
    static void *retired;
    return pool_next(&retired, 0x00ED73F0u, 0x00ED73ECu, 0x70u, size, "node");
}

static void *__cdecl load_link_pool(uint32_t size)
{
    static void *retired;
    return pool_next(&retired, 0x00ED7400u, 0x00ED73F8u, 0x50u, size, "link");
}

/* [tick] flame: the flame and glow frames of the placed Holy Candle (draw
 * 0x53FAC0, index at draw+0xF4) and of the scene flames 0x013D6E60 (step
 * 0x5461D0: glow +0x10, flame +0x14) advance once per tick. A tick is held
 * when frame x 30 / rate does not change, so they step 30 times a second.
 * The wrappers read the rate, so they stay installed at 30 Hz too. */
static int flame_hold(void)
{
    int32_t rate = *(volatile int32_t *)(uintptr_t)0x005D5248u;
    uint32_t frame = *(volatile uint32_t *)(uintptr_t)0x013DC324u;
    if (rate <= 30) {
        return 0;
    }
    return ((unsigned long long)frame * 30u / (unsigned)rate) ==
           ((unsigned long long)(frame - 1u) * 30u / (unsigned)rate);
}

/* [tick] voice_sync: 0x40D390 (thiscall, one stack argument, RET 4) returns
 * a voice's play position in 1/100 s as a tick counter x 100 / 30. Its only
 * reader is the subtitle sync 0x4D9D70, which seeks the line table to it, so
 * at 60 Hz the lines (the apartment radio) ran twice as fast and the
 * broadcast was stopped early. __fastcall takes ECX and EDX and clears its
 * stack argument, which matches the thiscall convention here (EDX unused). */
typedef int(__fastcall *Sh4VoicePositionFn)(void *self, int edx, int voice);
static int __fastcall voice_position(void *self, int edx, int voice)
{
    int32_t rate = *(volatile int32_t *)(uintptr_t)0x005D5248u;
    int position = ((Sh4VoicePositionFn)(uintptr_t)0x0040D390u)(self, edx, voice);
    if (rate > 30) {
        position = (int)((long long)position * 30 / rate);
    }
    return position;
}

/* [tick] ghost_attack: the world 2 ghosts (update 0x4B2C30) make six rolls
 * with 0x4215D0 (rand() / RAND_MAX) every tick, "rand < p". At 60 Hz they
 * come up twice as often per second. The wrapper returns the value scaled by
 * rate/30, so the chance per tick becomes p x 30/rate (all p are <= 0.01).
 * It reads the rate itself, so nothing is switched on F7. */
typedef float(__cdecl *Sh4Rand01Fn)(void);
static float __cdecl ghost_roll(void)
{
    int32_t rate = *(volatile int32_t *)(uintptr_t)0x005D5248u;
    float r = ((Sh4Rand01Fn)(uintptr_t)0x004215D0u)();
    if (rate > 30) {
        r = r * (float)rate / 30.0f;
    }
    return r;
}

/* [tick] enemy_rolls: the ghosts' idle roll at 0x4B0013 tests both ends of one
 * value (< 0.001 ... 0.003 and > 0.99), so it cannot be scaled. Here the roll
 * is made on 30 ticks a second, and the others get 0.5, which starts nothing.
 * The other rolls under this key only test "rand < p" (p <= 0.1) and use
 * ghost_roll. */
static float __cdecl enemy_roll_mid(void)
{
    if (flame_hold()) {
        return 0.5f;
    }
    return ((Sh4Rand01Fn)(uintptr_t)0x004215D0u)();
}

/* [tick] haunting: the hauntings in room 302 (0x010A5100, 15 x 0x40) count
 * their age in ticks. 0x547CB0 (index in EDX, ticks on the stack) adds one per
 * tick, and past 9000 a haunting fades by itself, so at 60 Hz it was gone in
 * half the time. The stub skips the ticks above 30 a second. */
static __declspec(naked) void haunting_age(void)
{
    __asm {
        push edx
        call flame_hold
        pop edx
        test eax, eax
        jz run
        ret
    run:
        mov ecx, 0x00547CB0
        jmp ecx
    }
}

/* The two living room windows rattle while haunting 1 is active (update callback
 * 0x54AC50): the wait between hops, the hop itself (one table entry per tick)
 * and its sound are counted in ticks. The callback only sets their position
 * and rotation, so a held tick returns at once and keeps the pose. The first
 * five bytes become a JMP here, as for the giant head's eyes. */
static __declspec(naked) void haunting_hop_entry(void)
{
    __asm {
        call flame_hold
        test eax, eax
        jz run
        ret
    run:
        push ebp
        mov ebp, esp
        and esp, 0xFFFFFFF0
        mov ecx, 0x0054AC56
        jmp ecx
    }
}

/* On entering the room 0x547D80 takes the play time 0x00FD5BD0 (in ticks)
 * minus 0x010A50F8, its value on the last tick in the room: 1800 or more may
 * start a new haunting. The wrapper returns a play time whose distance to the
 * last one is in 30 Hz ticks. The counter itself stays as it is, because its
 * other readers multiply by fps. */
static int32_t __cdecl haunting_away(void)
{
    int32_t rate = *(volatile int32_t *)(uintptr_t)0x005D5248u;
    int32_t play = *(volatile int32_t *)(uintptr_t)0x00FD5BD0u;
    int32_t last = *(volatile int32_t *)(uintptr_t)0x010A50F8u;

    if (rate <= 30 || play <= last) {
        return play;
    }
    return last + (int32_t)(((long long)play - last) * 30 / rate);
}

/* ---- 2026-12-04: more code that counts ticks (docs/validation/11-haunting-2026-12-04.md,
 * 11-coverage-2026-12-04.md). The game was built with link-time code generation, so a
 * caller may rely on registers a helper happens not to touch. The stubs below change
 * only what the replaced instructions changed, or registers that are loaded next. */

/* ZF clear on a tick above 30 a second, set otherwise. Keeps every register. */
static __declspec(naked) void hold_flag(void)
{
    __asm {
        push eax
        push ecx
        push edx
        call flame_hold
        test eax, eax
        pop edx
        pop ecx
        pop eax
        ret
    }
}

/* [tick] haunting: rand() (0x5771A6), or -1 on a held tick. Every test it is used
 * for fails on -1: (rand >> 1 & 3) < 1 and (rand & 0x1FE) == 0. */
static __declspec(naked) void haunting_rand(void)
{
    __asm {
        call hold_flag
        jnz held
        push 0x005771A6
        ret
    held:
        or eax, -1
        ret
    }
}

/* The television's flicker uses the value itself: the last one on a held tick. */
static int32_t g_tv_rand;
static __declspec(naked) void haunting_tv_rand(void)
{
    __asm {
        call hold_flag
        jnz held
        mov eax, 0x005771A6
        call eax
        mov g_tv_rand, eax
        ret
    held:
        mov eax, g_tv_rand
        ret
    }
}

/* The telephone's update 0x549600: waits and a sound, nothing to draw. */
static __declspec(naked) void haunting_phone_entry(void)
{
    __asm {
        call hold_flag
        jz run
        ret
    run:
        push ebx
        push ebp
        push esi
        push edi
        mov edi, dword ptr [esp + 0x14]
        push 0x00549608
        ret
    }
}

/* The dolls, in place of JA 0x5486F1 after CMP EAX,0Ch at 0x548614 (EAX = state).
 * 0x548628 is the jump table, 0x5486F1 the tail with the animation step. */
static __declspec(naked) void haunting_dolls(void)
{
    __asm {
        ja tail
        test eax, eax
        jz run
        call hold_flag
        jnz tail
    run:
        push 0x00548628
        ret
    tail:
        push 0x005486F1
        ret
    }
}

/* The clock, in place of CMP EAX,1388h at 0x546E21 (EAX and ST0 = strength). On a
 * held tick only the clip speed [ESP+18h] is set, and the old angle of the short
 * hand is left in ST0 for the FSTP at 0x546E85. */
static __declspec(naked) void haunting_clock(void)
{
    __asm {
        call hold_flag
        jnz held
        cmp eax, 0x1388
        push 0x00546E26
        ret
    held:
        fmul dword ptr ds:[0x005B745C]
        fstp dword ptr [esp + 0x18]
        fld dword ptr ds:[0x010A50B4]
        push 0x00546E84
        ret
    }
}

/* The sofa's alpha, in place of MOV ECX,[0x010A5758] at 0x54A6E6. */
static __declspec(naked) void haunting_sofa(void)
{
    __asm {
        mov ecx, dword ptr ds:[0x010A5758]
        call hold_flag
        jnz held
        push 0x0054A6EC
        ret
    held:
        push 0x0054A711
        ret
    }
}

/* [tick] wanderer: in place of CALL [EDI]; ADD ESP,8 at 0x4E06A6 (ESI = slot, pushed
 * twice, EDI = the state's entry in 0x622330). Returning 1 ends the handler loop. */
static __declspec(naked) void wanderer_state(void)
{
    __asm {
        movzx eax, word ptr [esi + 0x410]
        cmp eax, 1
        jb run
        cmp eax, 4
        ja run
        call hold_flag
        jz run
        mov eax, 1
        ret 8
    run:
        push esi
        call dword ptr [edi]
        add esp, 4
        ret 8
    }
}

/* [tick] objects: position +- speed +0x390 x 30/rate (0x4DD911, 0x4DD9BA). */
static __declspec(naked) void lift_open(void)
{
    __asm {
        fld dword ptr [esi + 0x390]
        fmul g_scene_step
        faddp st(1), st
        ret
    }
}

static __declspec(naked) void lift_close(void)
{
    __asm {
        fld dword ptr [esi + 0x390]
        fmul g_scene_step
        fchs
        faddp st(1), st
        ret
    }
}

/* 0x4D56A0 (slot in ECX) returns 1 when the object has arrived. */
static __declspec(naked) void object_drift(void)
{
    __asm {
        call hold_flag
        jnz held
        push 0x004D56A0
        ret
    held:
        xor eax, eax
        ret
    }
}

/* 0x4656E0(angle, target, largest step): the step is a turn per tick. */
static __declspec(naked) void object_turn(void)
{
    __asm {
        fld dword ptr [esp + 0x0C]
        fmul g_scene_step
        fstp dword ptr [esp + 0x0C]
        push 0x004656E0
        ret
    }
}

/* 0x4EAB20 gives the angle per tick of the wheels in the water prison: +-0.0491 rad while it turns, 0 when
 * it stands still, and a random angle of at most 0.0061 rad while it is blocked and shakes. */
typedef float(__cdecl *Sh4WheelAngleFn)(void);
static float __cdecl water_wheel_angle(void)
{
    float angle = ((Sh4WheelAngleFn)(uintptr_t)0x004EAB20u)();
    if (angle > 0.04f || angle < -0.04f) {
        return angle * g_scene_step;
    }
    return flame_hold() ? 0.0f : angle;
}

/* 0x4E28E0: MOV EAX,[ESP+4]; MOV EAX,[EAX+40Ch]; then it adds one to [EAX]. */
static __declspec(naked) void object_blink(void)
{
    __asm {
        call hold_flag
        jz run
        ret
    run:
        mov eax, dword ptr [esp + 4]
        mov eax, dword ptr [eax + 0x40C]
        push 0x004E28EA
        ret
    }
}

/* [tick] effects: MOV [sign],EAX of three camera shakes. The flags before it are
 * used by the jump after it. */
static __declspec(naked) void shake_sign_a(void)
{
    __asm {
        pushfd
        call hold_flag
        jnz held
        mov dword ptr ds:[0x00FD22D8], eax
    held:
        popfd
        ret
    }
}

static __declspec(naked) void shake_sign_b(void)
{
    __asm {
        pushfd
        call hold_flag
        jnz held
        mov dword ptr ds:[0x00FD2308], eax
    held:
        popfd
        ret
    }
}

static __declspec(naked) void shake_sign_c(void)
{
    __asm {
        pushfd
        call hold_flag
        jnz held
        mov dword ptr ds:[0x00FD3310], eax
    held:
        popfd
        ret
    }
}

/* ADD EDX,4; MOV EAX,EDX at 0x4E7B3D. */
static __declspec(naked) void event_fade_step(void)
{
    __asm {
        call hold_flag
        jnz held
        add edx, 4
    held:
        mov eax, edx
        ret
    }
}

/* MOV EAX,[0x01079AF0] at 0x4F4D16; INC EAX and the store follow. */
static __declspec(naked) void eye_close_count(void)
{
    __asm {
        mov eax, dword ptr ds:[0x01079AF0]
        call hold_flag
        jz run
        dec eax
    run:
        ret
    }
}

/* The overlay 0x443310: size [ESI] +- speed [ESI+4]. */
static __declspec(naked) void overlay_grow(void)
{
    __asm {
        fld dword ptr [esi + 4]
        fmul g_scene_step
        fadd dword ptr [esi]
        ret
    }
}

static __declspec(naked) void overlay_shrink(void)
{
    __asm {
        fld dword ptr [esi + 4]
        fmul g_scene_step
        fchs
        fadd dword ptr [esi]
        ret
    }
}

/* [tick] rumble: the vibration player 0x4F81B0, no arguments. */
static __declspec(naked) void rumble_step(void)
{
    __asm {
        call hold_flag
        jnz held
        push 0x004F81B0
        ret
    held:
        ret
    }
}

/* ---- 2026-12-05: the second round (docs/validation/12-second-round-2026-12-05.md). */

/* [tick] enemy_rolls: a timer that counts down by a random number per tick. */
static float __cdecl rand_slow(void)
{
    return ((Sh4Rand01Fn)(uintptr_t)0x004215D0u)() * g_scene_step;
}

/* [tick] dogs: 0x48D560 turns the dog (EAX) by the angle on the stack. The stub scales the angle and runs
 * the first three instructions. No caller reads the argument afterwards. */
static __declspec(naked) void dog_turn_entry(void)
{
    __asm {
        fld dword ptr [esp + 4]
        fmul g_scene_step
        fstp dword ptr [esp + 4]
        push ebp
        mov ebp, esp
        and esp, 0xFFFFFFF0
        push 0x0048D566
        ret
    }
}

/* [tick] dogs: the footstep starts on a clip frame number. Above 30 Hz the same frame is there on two ticks;
 * 0x44EC80 keeps the number from before this tick's step at +0x10 of the clip record. */
typedef int(__cdecl *Sh4DogFrameFn)(void *entity);
typedef void *(__cdecl *Sh4ClipRecordFn)(void *entity);
typedef int(__cdecl *Sh4EntitySoundFn)(void *entity, int sound);
static int __cdecl dog_step_sound(void *entity, int sound)
{
    if (*(volatile int32_t *)(uintptr_t)0x005D5248u > 30) {
        const uint8_t *record = (const uint8_t *)((Sh4ClipRecordFn)(uintptr_t)0x0045B8D0u)(entity);
        if (record != NULL &&
            *(const int32_t *)(record + 0x10) == ((Sh4DogFrameFn)(uintptr_t)0x0044E5A0u)(entity)) {
            return -1;
        }
    }
    return ((Sh4EntitySoundFn)(uintptr_t)0x0046E800u)(entity, sound);
}

/* [tick] effects: INC EAX; MOV [0x10A4F50],EAX at 0x544730. EAX is not read afterwards. */
static __declspec(naked) void gun_flash_count(void)
{
    __asm {
        call hold_flag
        jnz held
        inc eax
        mov dword ptr ds:[0x010A4F50], eax
    held:
        ret
    }
}

/* INC EAX; CMP EAX,3; MOV [ESI+14h],EAX at 0x4AA302; a JLE follows. */
static __declspec(naked) void walter_flash_count(void)
{
    __asm {
        call hold_flag
        jnz held
        inc eax
        mov dword ptr [esi + 0x14], eax
    held:
        cmp eax, 3
        ret
    }
}

/* [tick] enemy_rolls: DEC EAX; TEST EAX,EAX; MOV [EDI+B4h],EAX at 0x4CC9A2; a JNE follows. */
static __declspec(naked) void contact_count(void)
{
    __asm {
        call hold_flag
        jnz held
        dec eax
        mov dword ptr [edi + 0xB4], eax
    held:
        test eax, eax
        ret
    }
}

/* [tick] effects: 0x432FE0 steps the screen filter levels, sets the targets for the next tick and draws
 * (0x432F60). A held tick only draws. */
static __declspec(naked) void filter_step(void)
{
    __asm {
        call hold_flag
        jnz held
        push 0x00432FE0
        ret
    held:
        push 0x00432F60
        ret
    }
}

/* [tick] play_time: 0x55AE50 only changes EAX. */
static volatile int32_t g_play_rate = 60;
static __declspec(naked) void play_rate(void)
{
    __asm {
        mov eax, g_play_rate
        ret
    }
}

void patch_set_play_rate(int rate)
{
    g_play_rate = rate > 0 ? rate : 30;
}

/* Constants per tick, at their stock value at 30 Hz. */
static volatile float g_spin_step = 0.17453294f;
static volatile float g_fadeout_step = 0.025f;
static volatile float g_slide_step = 40.0f;
static volatile float g_sway_phase = 0.0001f;
static volatile float g_sway_turn = 0.01f;
static volatile float g_overlay_phase_a = 0.00161f;
static volatile float g_overlay_phase_b = 0.00101f;
static volatile float g_turn_ramp = 0.1f;
static volatile float g_foot_weight_30 = 0.3f;
static volatile float g_foot_weight_20 = 0.2f;
static volatile float g_foot_step = 4.0f;
static volatile float g_ease_20 = 0.2f;
static volatile float g_rate_float = 30.0f;
static volatile float g_dog_weave_run = 20.0f;
static volatile float g_dog_weave_walk = 4.0f;
static volatile float g_dog_head = 0.06981317f;
static volatile float g_dog_head_neg = -0.06981317f;
static volatile float g_medallion_floor = 0.01f;
static volatile float g_ease_10 = 0.1f;
static volatile float g_breath_decay = 0.998f;
static volatile float g_head_share = 0.16666667f;
static volatile float g_head_keep = 5.0f;
static volatile double g_dog_stuck = 20.0;
static volatile double g_parts_turn = 0.0785;
static volatile float g_figure_fade = 0.00125f;
static volatile float g_smoke_fade = 0.985f;
static volatile float g_flame_follow = 0.5f;
static volatile float g_flame_tail_30 = 0.3f;
static volatile float g_flame_tail_35 = 0.35f;
static volatile float g_flame_tail_40 = 0.4f;

/* A point that keeps the share f of its distance to a moving target on every tick stays f / (1 - f) ticks
 * behind it. The share that gives the same time behind at another rate. */
static float trail_share(double f, int rate)
{
    double ticks = f / (1.0 - f) * (double)rate / 30.0;
    return rate > 30 ? (float)(ticks / (1.0 + ticks)) : (float)f;
}

/* [tick] eileen_pose: 0x421D70(out, a, b, 0.2) -> 1 - 0.8^(30/rate). */
static __declspec(naked) void slerp_ease_20(void)
{
    __asm {
        fld g_ease_20
        fstp dword ptr [esp + 0x10]
        push 0x00421D70
        ret
    }
}

static void coverage_rate(int rate)
{
    float k = rate > 30 ? 30.0f / (float)rate : 1.0f;
    g_spin_step = 0.17453294f * k;
    g_fadeout_step = 0.025f * k;
    g_slide_step = 40.0f * k;
    g_sway_phase = 0.0001f * k;
    g_sway_turn = 0.01f * k;
    g_overlay_phase_a = 0.00161f * k;
    g_overlay_phase_b = 0.00101f * k;
    g_turn_ramp = 0.1f * k;
    g_foot_weight_30 = 0.3f * k;
    g_foot_weight_20 = 0.2f * k;
    g_foot_step = 4.0f * k;
    g_ease_20 = rate > 30 ? (float)(1.0 - pow(1.0 - 0.2f, 30.0 / (double)rate)) : 0.2f;
    g_rate_float = rate > 30 ? (float)rate : 30.0f;
    g_dog_weave_run = 20.0f * k;
    g_dog_weave_walk = 4.0f * k;
    g_dog_head = 0.06981317f * k;
    g_dog_head_neg = -0.06981317f * k;
    g_medallion_floor = 0.01f * k;
    g_ease_10 = rate > 30 ? (float)(1.0 - pow(0.9, 30.0 / (double)rate)) : 0.1f;
    g_breath_decay = rate > 30 ? (float)pow(0.998, 30.0 / (double)rate) : 0.998f;
    g_head_share = rate > 30 ? (float)(1.0 - pow(5.0 / 6.0, 30.0 / (double)rate)) : 0.16666667f;
    g_head_keep = rate > 30 ? 1.0f / g_head_share - 1.0f : 5.0f;
    g_dog_stuck = 20.0 * (double)k;
    g_parts_turn = 0.0785 * (double)k;
    g_figure_fade = 0.00125f * k * k;
    g_smoke_fade = rate > 30 ? (float)pow(0.985, 30.0 / (double)rate) : 0.985f;
    g_flame_follow = 1.0f - trail_share(0.5, rate);
    g_flame_tail_30 = trail_share(0.3, rate);
    g_flame_tail_35 = trail_share(0.35, rate);
    g_flame_tail_40 = trail_share(0.4, rate);
}

typedef int(__cdecl *Sh4FlameNextFn)(int next);
static int __cdecl flame_candle_next(int next)
{
    if (flame_hold()) {
        return next - 1; /* the caller passed index + 1 */
    }
    return ((Sh4FlameNextFn)(uintptr_t)0x00545A50u)(next);
}

typedef void(__cdecl *Sh4FlameStepFn)(void *entity);
static void __cdecl flame_scene_step(void *entity)
{
    if (!flame_hold()) {
        ((Sh4FlameStepFn)(uintptr_t)0x005461D0u)(entity);
    }
}

/* The flame step 0x5461D0 is also the update callback of flame entities in
 * the entity slots (the candles at the rock in world 3 scene 6), which the
 * slot walker 0x553850 calls directly every tick. Its first five bytes
 * (MOV EAX,[ESP+4]; PUSH ESI) become a JMP here: on a held tick it returns
 * at once, otherwise it runs those two instructions and goes on at
 * 0x5461D5. ECX is free: 0x5461DB loads it. */
static __declspec(naked) void flame_entity_entry(void)
{
    __asm {
        call flame_hold
        test eax, eax
        jz run
        ret
    run:
        mov eax, dword ptr [esp + 4]
        push esi
        mov ecx, 0x005461D5
        jmp ecx
    }
}

/* [tick] giant_head: the eyes of the giant head in the hospital (world 7,
 * scene 20) have the update callback 0x4E2EB0. It aims the eye at the player
 * and adds a new random yaw and pitch (+-0.1 rad, one call in four up to
 * +-0.4) on every call, so at 60 Hz they shook twice as often. The slot
 * walker 0x553850 calls it directly. Its first three instructions (six bytes)
 * become a JMP here: a held tick returns 1 and keeps the pose, otherwise the
 * stub runs them and goes on at 0x4E2EB6. The function keeps no other state. */
static __declspec(naked) void giant_head_entry(void)
{
    __asm {
        call flame_hold
        test eax, eax
        jz run
        mov eax, 1
        ret
    run:
        push ebp
        mov ebp, esp
        and esp, 0xFFFFFFF0
        mov ecx, 0x004E2EB6
        jmp ecx
    }
}

/* [tick] eileen: Eileen's update callback 0x44ADE0 counts nearly everything in
 * ticks: the step she takes (0x441AE0: position += direction x speed +0x190),
 * her speed ramp and turning (0x4473A0, 0x4478E0), waits, the five ticks
 * between two states (+0x354), hit and voice line timers, regeneration and
 * her condition (0x43FAB0). None of her decision code reads the frame time.
 *
 * So her decisions run on 30 ticks a second, exactly as at 30 Hz, and on the
 * ticks between the callback only does what has to happen every frame: it
 * walks, animates and draws her. The JMP at its entry comes here.
 *
 * A held tick runs
 *   0x445D50  the start of a tick (last position, for the collision), and its
 *             counters and resets are put back;
 *   0x43EC40, 0x43FAB0  hits and health. 0x43FAB0 also registers her as a
 *             source of haunting (0x53A8D0) and takes haunting damage with the
 *             real frame time, so it runs every tick. eileen_health() takes
 *             back its counted part, eileen_held_end() the rest;
 *   0x44C3E0  her voice line, without its tick counter;
 * and then goes on at 0x44AF91 with the mover, animation and drawing. */
#define EILEEN_F32(p, off) (*(float *)((uint8_t *)(p) + (off)))
#define EILEEN_I32(p, off) (*(int32_t *)((uint8_t *)(p) + (off)))
#define EILEEN_I16(p, off) (*(int16_t *)((uint8_t *)(p) + (off)))
#define EILEEN_U8(p, off) (*((uint8_t *)(p) + (off)))
#define EILEEN_TIMERS ((void *)(uintptr_t)0x00FCE0C0u) /* 4 x {entity, ticks left} */

static int g_eileen_held;      /* 1 inside a held tick */
static int g_eileen_turn;      /* 1 = g_eileen_dir is her heading before this tick's decisions */
static float g_eileen_dir[4];
static float *g_eileen_hp;
static float g_eileen_hp0, g_eileen_cond0, g_eileen_smooth0;
static struct {
    uint8_t dir[16], hit_pos[16], timers[32];
    float speed, last_speed;
    int32_t fatigue, ticks, push, hit, hit_id, hit_from, hit_kind, touch;
    int16_t hit_ticks, hold_ticks, attack;
    uint8_t request, haunting;
} g_eileen_save;

static int __cdecl eileen_hold(void *entity)
{
    uint8_t *work = (uint8_t *)(uintptr_t)(uint32_t)EILEEN_I32(entity, 0x408);
    g_eileen_held = 0;
    g_eileen_turn = 0;
    if (EILEEN_I16(entity, 0x410) == 0) {
        return 0; /* first tick: 0x44ABB0 sets her up */
    }
    if (flame_hold()) {
        g_eileen_held = 1;
        return 1;
    }
    if (*(volatile int32_t *)(uintptr_t)0x005D5248u == 60) {
        memcpy(g_eileen_dir, work + 0x170, sizeof(g_eileen_dir));
        g_eileen_turn = 1;
    }
    return 0;
}

static void __cdecl eileen_held_begin(uint8_t *work)
{
    memcpy(g_eileen_save.dir, work + 0x1C0, 16);
    memcpy(g_eileen_save.hit_pos, work + 0xC0, 16);
    memcpy(g_eileen_save.timers, EILEEN_TIMERS, 32);
    g_eileen_save.speed = EILEEN_F32(work, 0x190);
    g_eileen_save.last_speed = EILEEN_F32(work, 0x1D0);
    g_eileen_save.fatigue = EILEEN_I32(work, 0x30C);
    g_eileen_save.ticks = EILEEN_I32(work, 0xA4);
    g_eileen_save.push = EILEEN_I32(work, 0xB4);
    g_eileen_save.hit = EILEEN_I32(work, 0xD4);
    g_eileen_save.hit_id = EILEEN_I32(work, 0xD8);
    g_eileen_save.hit_from = EILEEN_I32(work, 0xDC);
    g_eileen_save.hit_ticks = EILEEN_I16(work, 0xE0);
    g_eileen_save.hold_ticks = EILEEN_I16(work, 0xE2);
    g_eileen_save.hit_kind = EILEEN_I32(work, 0xE4);
    g_eileen_save.touch = EILEEN_I32(work, 0xE8);
    g_eileen_save.request = EILEEN_U8(work, 0x212);
    g_eileen_save.haunting = EILEEN_U8(work, 0x28C);
    g_eileen_save.attack = EILEEN_I16(work, 0x294);
    g_eileen_hp = *(float **)work;
    g_eileen_hp0 = *g_eileen_hp;
    g_eileen_cond0 = EILEEN_F32(work, 8);
    g_eileen_smooth0 = EILEEN_F32(work, 0xC);
    EILEEN_I16(work, 0xE2) = 1; /* 0x43FAB0 takes no new hit; the next full tick does */
}

typedef void(__cdecl *Sh4EileenWorkFn)(void *work);
static void __cdecl eileen_held_end(uint8_t *work)
{
    int16_t voice = EILEEN_I16(work, 0x302);
    int16_t voice_ticks = EILEEN_I16(work, 0x304);

    memcpy(work + 0x1C0, g_eileen_save.dir, 16);
    memcpy(work + 0xC0, g_eileen_save.hit_pos, 16);
    memcpy(EILEEN_TIMERS, g_eileen_save.timers, 32);
    EILEEN_F32(work, 0x190) = g_eileen_save.speed;
    EILEEN_F32(work, 0x1D0) = g_eileen_save.last_speed;
    EILEEN_I32(work, 0x30C) = g_eileen_save.fatigue;
    EILEEN_I32(work, 0xA4) = g_eileen_save.ticks;
    EILEEN_I32(work, 0xB4) = g_eileen_save.push;
    EILEEN_I32(work, 0xD4) = g_eileen_save.hit;
    EILEEN_I32(work, 0xD8) = g_eileen_save.hit_id;
    EILEEN_I32(work, 0xDC) = g_eileen_save.hit_from;
    EILEEN_I16(work, 0xE0) = g_eileen_save.hit_ticks;
    EILEEN_I16(work, 0xE2) = g_eileen_save.hold_ticks;
    EILEEN_I32(work, 0xE4) = g_eileen_save.hit_kind;
    EILEEN_I32(work, 0xE8) = g_eileen_save.touch;
    EILEEN_U8(work, 0x212) = g_eileen_save.request;
    EILEEN_U8(work, 0x28C) = g_eileen_save.haunting;
    EILEEN_I16(work, 0x294) = g_eileen_save.attack;

    ((Sh4EileenWorkFn)(uintptr_t)0x0044C3E0u)(work);
    if (voice == 3 && EILEEN_I16(work, 0x302) == 3) {
        EILEEN_I16(work, 0x304) = voice_ticks; /* the length of a line without sound, in ticks */
    }
}

static __declspec(naked) void eileen_entry(void)
{
    __asm {
        push esi
        push edi
        mov edi, dword ptr [esp + 0x0C]
        push edi
        call eileen_hold
        add esp, 4
        test eax, eax
        jnz held
        mov ecx, 0x0044ADE6
        jmp ecx
    held:
        mov esi, dword ptr [edi + 0x408]
        push esi
        call eileen_held_begin
        add esp, 4
        mov eax, 0x00445D50 /* takes ESI */
        call eax
        cmp dword ptr [esi + 0xF0], 0
        jne away
        /* The same two pushes as at 0x44AE0F: 0x43FAB0 passes an uninitialised
         * local to 0x539E40, which holds what 0x43EC40 left on the stack. */
        push esi
        mov eax, 0x0043EC40
        call eax
        push esi
        mov eax, 0x0043FAB0
        call eax
        add esp, 8
    away:
        push esi
        call eileen_held_end
        /* The argument stays on the stack: ADD ESP,0x10 at 0x44AFA3 also removes
         * the one of the CALL 0x44C3E0 at 0x44AF87, which is skipped here. */
        mov ecx, 0x0044AF91
        jmp ecx
    }
}

/* Replaces MOV AL,[ESI+0x28C] at 0x43FBBF in 0x43FAB0, between the part that
 * is counted in ticks (regeneration, recovery, the 0.025 smoothing, whose new
 * +0x0C is still in ST0) and the part that uses the frame time. On a held
 * tick the first part is taken back. ECX and EDX are free here. */
static __declspec(naked) void eileen_health(void)
{
    __asm {
        cmp g_eileen_held, 0
        je done
        fstp st(0)
        fld g_eileen_smooth0
        mov ecx, g_eileen_hp
        mov eax, g_eileen_hp0
        mov dword ptr [ecx], eax
        mov eax, g_eileen_cond0
        mov dword ptr [esi + 8], eax
    done:
        mov al, byte ptr [esi + 0x28C]
        ret
    }
}

/* Replaces CALL 0x441AE0 at 0x44AF92. The mover adds direction x speed, so it
 * gets the speed x 30/rate; other code keeps the speed per 30 Hz tick. On the
 * tick that turns her she faces halfway, and the held tick the rest. */
static void __cdecl eileen_move(uint8_t *work)
{
    int32_t rate = *(volatile int32_t *)(uintptr_t)0x005D5248u;
    float *dir = (float *)(work + 0x170);
    float speed = EILEEN_F32(work, 0x190);
    float full[4];
    int half = 0;

    if (rate > 30) {
        EILEEN_F32(work, 0x190) = speed * 30.0f / (float)rate;
    }
    if (g_eileen_turn) {
        float dot = dir[0] * g_eileen_dir[0] + dir[2] * g_eileen_dir[2];
        g_eileen_turn = 0;
        if (dot > 0.5f && dot < 1.5f) { /* both are unit vectors in the ground plane */
            memcpy(full, dir, sizeof(full));
            dir[0] = 0.5f * (dir[0] + g_eileen_dir[0]);
            dir[2] = 0.5f * (dir[2] + g_eileen_dir[2]);
            half = 1;
        }
    }
    ((Sh4EileenWorkFn)(uintptr_t)0x00441AE0u)(work);
    if (half) {
        memcpy(dir, full, sizeof(full));
    }
    EILEEN_F32(work, 0x190) = speed;
    g_eileen_held = 0;
}

/* [tick] walkers: two more characters are built from Eileen's parts and have their own update: the one that
 * follows Henry in world 2 (0x4ED000) and Eileen in the last fight (0x44B110). Both begin a tick by storing
 * the last position and clearing the speed (0x4EB960, 0x445D50; the work block is in ESI). As for Eileen, a
 * held tick keeps the speed and direction of the tick before and goes straight to the mover, which gets the
 * speed x 30/rate (eileen_move). */
static struct {
    uint8_t dir[16];
    float speed, last_speed;
    int32_t fatigue, ticks;
    int16_t attack;
    uint8_t request;
} g_walker_save;

static int __cdecl walker_hold(uint8_t *work)
{
    g_eileen_turn = 0;
    if (flame_hold()) {
        memcpy(g_walker_save.dir, work + 0x1C0, 16);
        g_walker_save.speed = EILEEN_F32(work, 0x190);
        g_walker_save.last_speed = EILEEN_F32(work, 0x1D0);
        g_walker_save.fatigue = EILEEN_I32(work, 0x30C);
        g_walker_save.ticks = EILEEN_I32(work, 0xA4);
        g_walker_save.attack = EILEEN_I16(work, 0x294);
        g_walker_save.request = EILEEN_U8(work, 0x212);
        return 1;
    }
    if (*(volatile int32_t *)(uintptr_t)0x005D5248u == 60) {
        memcpy(g_eileen_dir, work + 0x170, sizeof(g_eileen_dir));
        g_eileen_turn = 1;
    }
    return 0;
}

static void __cdecl walker_held(uint8_t *work)
{
    memcpy(work + 0x1C0, g_walker_save.dir, 16);
    EILEEN_F32(work, 0x190) = g_walker_save.speed;
    EILEEN_F32(work, 0x1D0) = g_walker_save.last_speed;
    EILEEN_I32(work, 0x30C) = g_walker_save.fatigue;
    EILEEN_I32(work, 0xA4) = g_walker_save.ticks;
    EILEEN_I16(work, 0x294) = g_walker_save.attack;
    EILEEN_U8(work, 0x212) = g_walker_save.request;
}

/* Replaces CALL 0x4EB960 at 0x4ED0A8. EBX = entity, ESI = work. +0x210 (the state on the last full tick) is
 * 0 only on the tick that creates her. */
static __declspec(naked) void follower_tick(void)
{
    __asm {
        cmp byte ptr [esi + 0x210], 0
        je run
        push esi
        call walker_hold
        add esp, 4
        test eax, eax
        jnz held
    run:
        push 0x004EB960
        ret
    held:
        mov eax, 0x004EB960
        call eax
        push esi
        call walker_held
        add esp, 4
        mov dword ptr [esp], 0x004ED143
        ret
    }
}

/* Replaces CALL 0x445D50 at 0x44B1B8. EDI = entity, ESI = work. She walks in states 2 and 3; from state 4 on
 * an animation moves her, and nothing is held. State 1 is one tick that falls through into state 2, whose
 * first step (sub-state 0, 0x447240) picks her first clip (work +0x128); a held tick there left the clip at
 * none and 0x43E670 read 0x28 from NULL at 0x43E775 (crash at the start of the fight, 2026-12-05). So the
 * first tick of a state or sub-state, and any tick without a clip, runs in full. */
static __declspec(naked) void finale_tick(void)
{
    __asm {
        mov ax, word ptr [edi + 0x410]
        sub ax, 2
        cmp ax, 1
        ja run
        cmp word ptr [edi + 0x412], 0
        je run
        cmp dword ptr [esi + 0x128], -1
        je run
        push esi
        call walker_hold
        add esp, 4
        test eax, eax
        jnz held
    run:
        push 0x00445D50
        ret
    held:
        mov eax, 0x00445D50
        call eax
        push esi
        call walker_held
        add esp, 4
        mov dword ptr [esp], 0x0044B368
        ret
    }
}

/* [tick] spring: 0x4216D0(x*, v*, target, amp, shape, stiff, damp) is a
 * damped spring with a random kick, stepped once per tick by 25 callers
 * (mostly enemy code; first seen on the world 4 peephole creatures, update
 * 0x4AD030 -> 0x4AC930):
 *     v = (v + 0x421680(-amp, shape) - (x - target) x stiff) x damp; x += v
 * At 60 Hz it swung and was kicked twice as often per second. Above 30 Hz
 * the stub rewrites damp, stiff and amp on the caller's stack (cdecl: the
 * arguments belong to the callee) so that rate/30 steps equal one 30 Hz
 * step: the step matrix [[1-dk, d], [-dk, d]] gets the eigenvalues of the
 * 30 Hz matrix raised to 30/rate (det = d, so damp^(30/rate); the trace
 * gives stiff), and the kick, a velocity impulse, is scaled by
 * (30/rate)^1.5 so the shaking per second keeps its size. v is then in
 * per-tick units (half at 60 Hz); the callers read x. At 30 Hz the stub only
 * replays the two instructions it replaced, so the stock path is unchanged. */
static void spring_params(double rate, float *damp, float *stiff, float *amp)
{
    double e = 30.0 / rate;
    double d = *damp;
    double k = *stiff;
    double d_h;
    double k_h;
    double sum = -1.0;

    if (d > 0.0 && d < 1.0 && k > 0.0) {
        double tr = 1.0 + d - d * k;
        double disc = tr * tr - 4.0 * d;
        if (disc < 0.0) {
            double rho = sqrt(d);
            double c = tr / (2.0 * rho);
            if (c > 1.0) {
                c = 1.0;
            } else if (c < -1.0) {
                c = -1.0;
            }
            sum = 2.0 * pow(rho, e) * cos(acos(c) * e);
        } else {
            double root = sqrt(disc);
            double l1 = (tr + root) * 0.5;
            double l2 = (tr - root) * 0.5;
            if (l1 > 0.0 && l2 > 0.0) {
                sum = pow(l1, e) + pow(l2, e);
            }
        }
    }
    if (sum >= 0.0) {
        d_h = pow(d, e);
        k_h = (1.0 + d_h - sum) / d_h;
    } else {
        /* outside the stock range (no damping, overshooting step): the
         * small-step rule */
        d_h = d > 0.0 ? pow(d, e) : d;
        k_h = k * e * e;
    }
    *damp = (float)d_h;
    *stiff = (float)k_h;
    *amp = (float)(*amp * e * sqrt(e));
}

static void __cdecl spring_adjust(uint8_t *args)
{
    int32_t rate = *(volatile int32_t *)(uintptr_t)0x005D5248u;
    float amp;
    float stiff;
    float damp;

    if (rate <= 30 || rate > 480) {
        return;
    }
    memcpy(&amp, args + 12, 4);
    memcpy(&stiff, args + 20, 4);
    memcpy(&damp, args + 24, 4);
    spring_params((double)rate, &damp, &stiff, &amp);
    memcpy(args + 12, &amp, 4);
    memcpy(args + 20, &stiff, 4);
    memcpy(args + 24, &damp, 4);
}

/* Replaces MOV EAX,[ESP+0x14] and the first byte of FLD [ESP+0x10] at
 * 0x4216D0. EAX, ECX and EDX are free at the entry of a cdecl function (ECX
 * is pushed at 0x4216DB only to reserve a slot), and the x87 stack is empty. */
static __declspec(naked) void spring_entry(void)
{
    __asm {
        mov eax, dword ptr ds:[0x005D5248]
        cmp eax, 30
        jle run
        lea eax, [esp + 4]
        push eax
        call spring_adjust
        add esp, 4
    run:
        mov eax, dword ptr [esp + 0x14]
        fld dword ptr [esp + 0x10]
        mov ecx, 0x004216D8
        jmp ecx
    }
}

/* [tick] spring, in the peephole creatures' update 0x4AC930: the height
 * spring decays x 0.95 per tick (0x4ACA49) and each node point follows its
 * target by 0.2 per tick (0x4ACC47/58/6B). Both as per second at 30 Hz. */
static volatile float g_spring_decay = 0.95f;
static volatile float g_spring_follow = 0.2f;

/* [tick] slug: the slugs' tail follow factor work+0xA4 ramps by 0.05 per
 * tick (0x4898DB/0x4898F8); here 0.05 x 30/rate. */
static volatile float g_slug_ramp = 0.05f;

static void spring_rate(int rate)
{
    double k;
    if (rate <= 30) {
        g_spring_decay = 0.95f;
        g_spring_follow = 0.2f;
        g_slug_ramp = 0.05f;
        return;
    }
    k = 30.0 / (double)rate;
    g_spring_decay = (float)pow(0.95f, k);
    g_spring_follow = (float)(1.0 - pow(1.0 - 0.2f, k));
    g_slug_ramp = (float)(0.05f * k);
}

/* [tick] slug: 0x48A080(entity) pulls the slug's four body points toward
 * their chain targets, p = target + (p - target) x f per tick, with
 * f = work+0xA4, halved when work+0x90 != 0 (work = *(*(entity+0x408)+0x24)).
 * Above 30 Hz the wrapper sets +0xA4 for the call so that the factor used is
 * (f x m)^(30/rate), the stock follow per second, and puts it back. */
typedef void(__cdecl *Sh4EntityFn)(void *entity);
static void __cdecl slug_tail(void *entity)
{
    int32_t rate = *(volatile int32_t *)(uintptr_t)0x005D5248u;
    float *work = NULL;
    float saved = 0.0f;

    if (rate > 30 && rate <= 480 && entity != NULL) {
        uint8_t *p408 = *(uint8_t **)((uint8_t *)entity + 0x408);
        if (p408 != NULL) {
            work = *(float **)(p408 + 0x24);
        }
        if (work != NULL) {
            double m = *(int32_t *)((uint8_t *)work + 0x90) != 0 ? 0.5 : 1.0;
            double f = (double)work[0xA4 / 4] * m;
            saved = work[0xA4 / 4];
            if (f > 0.0) {
                work[0xA4 / 4] = (float)(pow(f, 30.0 / (double)rate) / m);
            }
        }
    }
    ((Sh4EntityFn)(uintptr_t)0x0048A080u)(entity);
    if (work != NULL) {
        work[0xA4 / 4] = saved;
    }
}

/* [tick] slug: the slug crawl 0x4896B0 turns the body every tick by the angle
 * in work+0x88 (0x421B30 builds the axis-angle quaternion at 0x48980D). The
 * angle is a turn per tick, so it is scaled by 30/rate. */
typedef void(__cdecl *Sh4AxisAngleFn)(float *out, const float *axis, float angle);
static void __cdecl slug_turn(float *out, const float *axis, float angle)
{
    int32_t rate = *(volatile int32_t *)(uintptr_t)0x005D5248u;
    if (rate > 30 && rate <= 480) {
        angle = angle * 30.0f / (float)rate;
    }
    ((Sh4AxisAngleFn)(uintptr_t)0x00421B30u)(out, axis, angle);
}

/* [tick] crawler: the enemy 0x476170 is built like the slugs. 0x475BC0 (entity
 * in EAX) pulls its four body points toward their chain targets,
 * p = target + (p - target) x f per tick, with f = work+0x60
 * (work = *(*(entity+0x408)+0x24)). Above 30 Hz the factor is f^(30/rate) for
 * the call, the stock follow per second, and is put back afterwards. */
static void __cdecl crawler_follow_run(void *entity)
{
    int32_t rate = *(volatile int32_t *)(uintptr_t)0x005D5248u;
    float *work = NULL;
    /* volatile: the compiler does not know that the call below may change the
     * XMM registers, and kept the value in xmm0. */
    volatile float saved = 0.0f;

    if (rate > 30 && rate <= 480 && entity != NULL) {
        uint8_t *p408 = *(uint8_t **)((uint8_t *)entity + 0x408);
        if (p408 != NULL) {
            work = *(float **)(p408 + 0x24);
        }
        if (work != NULL) {
            saved = work[0x60 / 4];
            if (saved > 0.0f) {
                work[0x60 / 4] = (float)pow((double)saved, 30.0 / (double)rate);
            }
        }
    }
    __asm {
        mov eax, entity
        mov ecx, 0x00475BC0
        call ecx
    }
    if (work != NULL) {
        work[0x60 / 4] = saved;
    }
}

static __declspec(naked) void crawler_follow(void)
{
    __asm {
        push eax
        call crawler_follow_run
        add esp, 4
        ret
    }
}

/* Pulls the playhead back so that the stepper's own `+0x34 += +0x38`
 * nets step x 30/rate. The remainder of the division is spread over ticks
 * with the frame counter, so the long-run speed is exact. Only above 30 Hz. */
static int32_t anim_scale(int32_t step)
{
    int32_t rate;
    long long num;
    int32_t net, rem;
    rate = *(volatile int32_t *)(uintptr_t)0x005D5248u;
    if (rate <= 30 || rate > 480) {
        return step;
    }
    num = (long long)step * 30;
    net = (int32_t)(num / rate);
    rem = (int32_t)(num % rate);
    if (rem != 0) {
        uint32_t frame = *(volatile uint32_t *)(uintptr_t)0x013DC324u;
        uint32_t r = (uint32_t)(rem < 0 ? -rem : rem);
        if ((uint32_t)(((unsigned long long)frame * r) % (uint32_t)rate) < r) {
            net += rem < 0 ? -1 : 1;
        }
    }
    return net;
}

static void anim_step_adjust(int32_t *work)
{
    int32_t step;
    if (work == NULL || work[0] == 0) {
        return;
    }
    step = work[0xE];
    work[0xD] -= step - anim_scale(step);
}

typedef void(__cdecl *GameWorkFn)(int32_t *work);

/* Replaces CALL 0x418E80 at 0x4192A6, the last call in sgAnimeStep 0x4192A0
 * before its add. */
static void __cdecl anim_pre_step(int32_t *work)
{
    ((GameWorkFn)(uintptr_t)0x00418E80u)(work);
    anim_step_adjust(work);
}

/* Replaces the three calls of the second stepper 0x4184D0 (0x4195DC, 0x4195E2,
 * 0x55AE88). */
static void __cdecl anim_step_b(int32_t *work)
{
    anim_step_adjust(work);
    ((GameWorkFn)(uintptr_t)0x004184D0u)(work);
}

/* Replaces CALL 0x418480 (playhead += delta) at 0x419610 and 0x55AF4F, where
 * the delta is derived from the step (0x4184C0) for a synced or blended
 * clip: scaled by 30/rate like the step. */
typedef void(__cdecl *GameWorkAddFn)(int32_t *work, int32_t delta);
static void __cdecl anim_add_delta(int32_t *work, int32_t delta)
{
    ((GameWorkAddFn)(uintptr_t)0x00418480u)(work, anim_scale(delta));
}

/* [tick] scene_jump: the scene motion player 0x560860 (context 0x01076CE0)
 * blends every channel between two streamed 30 Hz frames with
 * frac = (frame - f0) / (f1 - f0). At 30 Hz frac is always 0; at 60 Hz it is
 * 0.5 every other tick, so a value that jumps between two frames (the subway
 * escalator steps wrapping back by one step, a camera cut) is drawn halfway for
 * one tick. Above 30 Hz these wrappers blend with frac 0 across such a jump,
 * which is what 30 Hz shows (docs/validation/10-scene-jump-2026-12-01.md). */
#define SCENE_JUMP_POS 40.0f      /* units between two 30 Hz frames */
#define SCENE_JUMP_COS 0.8660254f /* |dot| below this: more than 60 degrees between two frames */
typedef void(__cdecl *GameBlendFn)(float *out, const float *a, const float *b, float frac);

static int scene_fast(void)
{
    return *(volatile int32_t *)(uintptr_t)0x005D5248u > 30;
}

/* Replaces CALL 0x41B9C0 (xyz lerp, w from a) at 0x5604DC. */
static void __cdecl scene_lerp(float *out, const float *a, const float *b, float frac)
{
    if (frac != 0.0f && scene_fast()) {
        float dx = b[0] - a[0];
        float dy = b[1] - a[1];
        float dz = b[2] - a[2];
        if (dx * dx + dy * dy + dz * dz > SCENE_JUMP_POS * SCENE_JUMP_POS) {
            frac = 0.0f;
        }
    }
    ((GameBlendFn)(uintptr_t)0x0041B9C0u)(out, a, b, frac);
}

/* Replaces CALL 0x41C370 (thunk of the quaternion slerp 0x421D70) at 0x5605FC. */
static void __cdecl scene_slerp(float *out, const float *a, const float *b, float frac)
{
    if (frac != 0.0f && scene_fast()) {
        float dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
        if (dot < 0.0f) {
            dot = -dot;
        }
        if (dot < SCENE_JUMP_COS) {
            frac = 0.0f;
        }
    }
    ((GameBlendFn)(uintptr_t)0x0041C370u)(out, a, b, frac);
}

/* Replaces CALL 0x41C6C0 at 0x56067C in the scene channel type 13 blend
 * 0x560660, reached when the scene's header version (0x012E7C70, set by
 * 0x5607F0) is 1 or more; with version 0, 0x560310 maps type 13 to 0x80, the
 * path above. 0x41C6C0 takes int16 quaternions (x 1/32768) and calls the same
 * slerp 0x421D70. Found by the wrapped-call audit (docs/local/, 2026-12-02). */
typedef void(__cdecl *GameBlend16Fn)(float *out, const int16_t *a, const int16_t *b, float frac);
static void __cdecl scene_slerp16(float *out, const int16_t *a, const int16_t *b, float frac)
{
    if (frac != 0.0f && scene_fast()) {
        float dot = ((float)a[0] * b[0] + (float)a[1] * b[1] + (float)a[2] * b[2] +
                     (float)a[3] * b[3]) * (1.0f / (32768.0f * 32768.0f));
        if (dot < 0.0f) {
            dot = -dot;
        }
        if (dot < SCENE_JUMP_COS) {
            frac = 0.0f;
        }
    }
    ((GameBlend16Fn)(uintptr_t)0x0041C6C0u)(out, a, b, frac);
}

/* [tick] screen_fade: the event screen fade (level 0x0137F98C, target
 * 0x0137F990, integer speed 0x0137F988, 0..0x80; set by 0x565CB0, stepped once
 * per tick by 0x565CD0 from 0x4EFC07). Script fades compute the speed as
 * _ftol(128 / (seconds x fps)): a fade between 2.13 and 4.27 s gets 1 at 30 and
 * 0 at 60, and a speed of 0 never reaches the target (part 2 of the toilet
 * scene, world 2, stayed black). The _ftol calls of those sites return the
 * stock 30 Hz speed scaled by 30/rate instead; a fraction is passed as a
 * negative 8.8 fixed-point value, which only the DLL stepper below reads (the
 * speed global has no other reader). docs/validation/10-screen-fade-2026-12-01.md */
#define VA_FADE_SPEED 0x0137F988u
#define VA_FADE_LEVEL 0x0137F98Cu
#define VA_FADE_TARGET 0x0137F990u
static int32_t g_fade_frac;
static int32_t g_fade_last_speed;
static int32_t g_fade_last_target = -1;

static int32_t __cdecl fade_speed_encode(float per_tick)
{
    int32_t rate = *(volatile int32_t *)(uintptr_t)0x005D5248u;
    int32_t s30;
    int32_t q;
    if (rate <= 30 || rate > 480) {
        return (int32_t)per_tick; /* _ftol truncates */
    }
    /* per_tick = 128 / (seconds x rate): the stock speed is per_tick x rate / 30 */
    s30 = (int32_t)((double)per_tick * (double)rate / 30.0 + 1e-4);
    if (s30 <= 0) {
        return 0; /* stalls at 30 Hz as well */
    }
    q = (int32_t)(((long long)s30 * 30 * 256) / rate);
    if (q <= 0) {
        q = 1;
    }
    if ((q & 0xFF) == 0) {
        return q >> 8;
    }
    return -q;
}

/* Replaces CALL 0x575E30 (_ftol: ST0 -> EAX, pops ST0) right before the
 * speed is pushed for 0x565CB0. */
static __declspec(naked) void fade_speed_ftol(void)
{
    __asm {
        sub esp, 4
        fstp dword ptr [esp]
        call fade_speed_encode
        add esp, 4
        ret
    }
}

/* Replaces CALL 0x565CB0(target, speed) with a constant speed, a number per tick. 0x565CB0 leaves the speed
 * in ECX and does not touch EDX. */
static int32_t __cdecl fade_speed_scaled(int32_t speed)
{
    int32_t rate = *(volatile int32_t *)(uintptr_t)0x005D5248u;
    return rate > 30 ? fade_speed_encode((float)speed * 30.0f / (float)rate) : speed;
}

static __declspec(naked) void fade_set(void)
{
    __asm {
        push edx
        push dword ptr [esp + 0x0C]
        call fade_speed_scaled
        add esp, 4
        pop edx
        mov dword ptr ds:[0x0137F988], eax
        mov eax, dword ptr [esp + 4]
        mov dword ptr ds:[0x0137F990], eax
        mov ecx, dword ptr [esp + 8]
        ret
    }
}

typedef void(__cdecl *GameFadeDrawFn)(int32_t level);

/* Replaces CALL 0x565CD0 at 0x4EFC07. A speed >= 0 runs the original. */
static void __cdecl fade_step(void)
{
    volatile int32_t *level = (volatile int32_t *)(uintptr_t)VA_FADE_LEVEL;
    int32_t speed = *(volatile int32_t *)(uintptr_t)VA_FADE_SPEED;
    int32_t target = *(volatile int32_t *)(uintptr_t)VA_FADE_TARGET;
    int32_t cur, diff, dist, step;
    if (speed >= 0) {
        g_fade_frac = 0;
        g_fade_last_speed = speed;
        ((GameVoidFn)(uintptr_t)0x00565CD0u)();
        return;
    }
    if (speed != g_fade_last_speed || target != g_fade_last_target) {
        g_fade_frac = 0;
        g_fade_last_speed = speed;
        g_fade_last_target = target;
    }
    g_fade_frac += -speed;
    step = g_fade_frac >> 8;
    g_fade_frac &= 0xFF;
    cur = *level;
    diff = target - cur;
    dist = diff < 0 ? -diff : diff;
    if (dist <= step) {
        cur = target;
    } else {
        cur += diff > 0 ? step : -step;
    }
    *level = cur;
    if (cur != 0) {
        ((GameFadeDrawFn)(uintptr_t)0x00565970u)(cur);
    }
}

/* Street outside the apartment window (docs/validation/09-window-street-2026-11-30.md):
 * the car (0x54CD90) and pedestrian (0x550300) update callbacks move per tick
 * with no dt. The entity walker 0x553850 calls slot+0x404 (cdecl, the slot as
 * the only argument) once per tick; these wrappers replace the pointer the
 * spawners store and forward on 30 of every `rate` ticks, decided from the
 * frame counter so every entity steps on the same ticks. The rate is read from
 * the fps global each call, so F7 and the menu switch need no re-patching. */
#define VA_FRAME_COUNTER 0x013DC324u
#define VA_FPS_GLOBAL 0x005D5248u
typedef void (__cdecl *GameSlotFn)(uint32_t slot);

static int street_step_now(void)
{
    uint32_t frame = *(volatile uint32_t *)(uintptr_t)VA_FRAME_COUNTER;
    int32_t rate = *(volatile int32_t *)(uintptr_t)VA_FPS_GLOBAL;
    if (rate <= 30) {
        return 1;
    }
    return ((uint64_t)frame * 30u) / (uint32_t)rate != ((uint64_t)(frame - 1u) * 30u) / (uint32_t)rate;
}

static void __cdecl street_car_fenced(uint32_t slot)
{
    if (street_step_now()) {
        ((GameSlotFn)(uintptr_t)0x0054CD90u)(slot);
    }
}

static void __cdecl street_ped_fenced(uint32_t slot)
{
    if (street_step_now()) {
        ((GameSlotFn)(uintptr_t)0x00550300u)(slot);
    }
}

/* [tick] street_spawn, [tick] objects: update callbacks that run 30 times a second.
 * State 0 (slot+0x410) always runs: it sets the object up or steps its clip. */
static int slot_step_now(uint32_t slot)
{
    return *(volatile uint16_t *)(uintptr_t)(slot + 0x410u) == 0 || street_step_now();
}

static void __cdecl street_car_spawner(uint32_t slot)
{
    if (slot_step_now(slot)) {
        ((GameSlotFn)(uintptr_t)0x0054E1A0u)(slot);
    }
}

static void __cdecl street_ped_spawner(uint32_t slot)
{
    if (slot_step_now(slot)) {
        ((GameSlotFn)(uintptr_t)0x00550B10u)(slot);
    }
}

static void __cdecl object_passer(uint32_t slot)
{
    if (slot_step_now(slot)) {
        ((GameSlotFn)(uintptr_t)0x004E7270u)(slot);
    }
}

/* [input] mouse_look: 1:1 first-person mouse look (docs/validation/09-mouse-2026-11-30.md).
 * 0x52DBD0 turns yaw by look_x * kyaw and pitch by look_y * |look_y| * kpitch
 * per tick; the wrapper sets look_x/look_y so those steps equal the mouse
 * counts of the tick times the sensitivity (radians per count). The step
 * factors are read from the live operands, so [tick] mouse and F7 are
 * honoured. Default sensitivity 1/360 rad per count = the stock linear yaw. */
#define VA_LOOK_INPUT 0x010A1890u      /* +0x10 look_y, +0x14 look_x */
#define VA_MOUSE_DX 0x005FF270u
#define VA_MOUSE_DY 0x005FF274u
#define VA_INVERT_Y 0x01091AE6u        /* byte, options menu */
#define VA_RUN_FACTOR 0x010A1A4Cu      /* [0x52EEE0 input + 0x4C] */
typedef uint32_t (__cdecl *GameRetFn)(void);
static float g_look_sens_x = (float)(1.0 / 360.0);
static float g_look_sens_y = (float)(1.0 / 360.0);

void patch_set_mouse_look(int percent_x, int percent_y)
{
    g_look_sens_x = (float)(percent_x / 100.0 / 360.0);
    g_look_sens_y = (float)(percent_y / 100.0 / 360.0);
}

static float operand_float(uint32_t operand_va)
{
    const float *p = *(const float *const *)(uintptr_t)operand_va;
    return *p;
}

static uint32_t __cdecl fp_look_input(void)
{
    uint32_t result = ((GameRetFn)(uintptr_t)0x0052E0B0u)();
    int32_t dx, dy;
    float *look = (float *)(uintptr_t)VA_LOOK_INPUT;
    /* The first-person camera follows the body only by per-tick deltas
     * (0x500C10). While its look-at runs (0x010834C0 == 1, e.g. turning
     * toward the chest after the click), the delta is the look-at's own
     * 10 % step (0x4FFDA0 -> 0x52D560) and a mouse turn of the body is lost
     * to the camera: walk and view stay apart afterwards. So the mouse stays
     * silent then, and under 0x52E0B0's own input gate (the interaction lock
     * 0x010835D8, set later in 0x501320 state 2)
     * (docs/validation/10-look-lock-2026-12-01.md). */
    if (*(volatile int32_t *)(uintptr_t)0x010834C0u == 1 ||
        *(volatile int32_t *)(uintptr_t)0x010A1134u >= 100 ||
        *(volatile int32_t *)(uintptr_t)0x00FD5BB0u != 0 ||
        (*(volatile int32_t *)(uintptr_t)0x010835D8u != 0 &&
         *(volatile int32_t *)(uintptr_t)0x013D7B18u == 0)) {
        return result;
    }
    dx = *(volatile int32_t *)(uintptr_t)VA_MOUSE_DX;
    dy = *(volatile int32_t *)(uintptr_t)VA_MOUSE_DY;
    if (dx != 0) {
        float kyaw = operand_float(0x0052DC73u);
        if (kyaw > 0.0f) {
            look[5] = (float)dx * g_look_sens_x / kyaw;
        }
    }
    if (dy != 0) {
        float run = *(volatile float *)(uintptr_t)VA_RUN_FACTOR;
        float kpitch = run != 0.0f
                           ? run * operand_float(0x0052DC54u) * operand_float(0x0052DC5Au)
                           : operand_float(0x0052DC35u);
        if (kpitch < 0.0f) {
            kpitch = -kpitch;
        }
        if (kpitch > 0.0f) {
            /* stock: look_y = dy * (invert ? -1 : 1) * -1/24 */
            int invert = *(volatile uint8_t *)(uintptr_t)VA_INVERT_Y != 0;
            float sign = ((dy > 0) != invert) ? -1.0f : 1.0f;
            float step = (float)(dy < 0 ? -dy : dy) * g_look_sens_y;
            look[4] = sign * (float)sqrt(step / kpitch);
        }
    }
    return result;
}

/* [input] pan_key: mouse pan of the stock third-person camera. 0x5033C0 (A)
 * and 0x503EA0 (B) turn the aim by right-stick look offsets: yaw = stick_x *
 * kx, pitch = stick_y * ky (A: 0.2793, -0.2618; B: 0.5236, -0.1396 rad), via
 * 0x4FEDC0. The mouse never reaches them. While the key is held the mouse
 * turns a pan angle in radians at the first-person sensitivity (mouse_sens,
 * 1/360 rad per count at 100 %), the same in both cameras and on both axes,
 * clamped to pan_range; on release it glides back. Each axis wrapper adds the
 * pan as stick units of its own camera. Updated once per tick (frame
 * counter). */
typedef float (__cdecl *GameAxisFn)(int which);
typedef void (__cdecl *GameAimFn)(float *out, const float *target, const float *eye, float yaw,
                                  float pitch);
#define VA_GAME_HWND 0x006E7D90u
#define CAM_A_KX 0.27925268f
#define CAM_A_KY (-0.2617994f)
#define CAM_B_KX 0.5235988f
#define CAM_B_KY (-0.13962634f)
static int g_pan_key;
static float g_pan_sign_x = 1.0f;  /* +1: the view follows the mouse (owner, 0.9.31) */
static float g_pan_sign_y = 1.0f;
static float g_pan_range_x = 0.785398f; /* radians */
static float g_pan_range_y = 0.436332f;
static float g_pan_yaw;   /* yaw argument of 0x4FEDC0, radians */
static float g_pan_pitch; /* pitch argument, radians; positive looks up (owner run) */
static uint32_t g_pan_frame;
static int g_pan_held;
static int32_t g_pan_dx;
static int32_t g_pan_dy;
static float g_pan_stick_x;
static float g_pan_stick_y;
/* [debug] cam: per-tick camera log while the pan key is held or the pan is
 * not yet back at 0 (docs/validation/09-mouse-2026-11-30.md) */
static int g_debug_cam;
static unsigned g_debug_cam_lines;

void patch_set_debug_cam(int on)
{
    g_debug_cam = on;
}
static WNDPROC g_pan_prev_proc;
static int g_pan_hooked;

void patch_set_mouse_pan(int vkey, int invert_x, int invert_y, int range_x_deg, int range_y_deg)
{
    g_pan_key = vkey;
    g_pan_sign_x = invert_x ? -1.0f : 1.0f;
    g_pan_sign_y = invert_y ? -1.0f : 1.0f;
    g_pan_range_x = (float)(range_x_deg * SH4_PI / 180.0);
    g_pan_range_y = (float)(range_y_deg * SH4_PI / 180.0);
}

/* With Alt as the pan key, releasing Alt alone would open the window menu
 * (SC_KEYMENU) and swallow the next key; drop that one system command. */
static LRESULT CALLBACK pan_wndproc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    if (msg == WM_SYSCOMMAND && (wparam & 0xFFF0u) == SC_KEYMENU && lparam == 0) {
        return 0;
    }
    return CallWindowProcA(g_pan_prev_proc, hwnd, msg, wparam, lparam);
}

static int pan_key_down(void)
{
    HWND game = *(HWND *)(uintptr_t)VA_GAME_HWND;
    DWORD pid = 0;
    HWND front = GetForegroundWindow();
    if (front == NULL) {
        return 0;
    }
    GetWindowThreadProcessId(front, &pid);
    if (pid != GetCurrentProcessId()) {
        return 0;
    }
    if (!g_pan_hooked && game != NULL) {
        g_pan_hooked = 1;
        if (g_pan_key == VK_MENU || g_pan_key == VK_LMENU || g_pan_key == VK_RMENU) {
            g_pan_prev_proc = (WNDPROC)SetWindowLongPtrA(game, GWLP_WNDPROC, (LONG_PTR)pan_wndproc);
        }
    }
    return g_pan_key != 0 && (GetAsyncKeyState(g_pan_key) & 0x8000) != 0;
}

static float clamp_range(float v, float range)
{
    return v > range ? range : (v < -range ? -range : v);
}

static void pan_update(void)
{
    uint32_t frame = *(volatile uint32_t *)(uintptr_t)VA_FRAME_COUNTER;
    if (frame == g_pan_frame) {
        return;
    }
    g_pan_frame = frame;
    g_pan_held = pan_key_down();
    g_pan_dx = 0;
    g_pan_dy = 0;
    if (g_pan_held) {
        int32_t dx = *(volatile int32_t *)(uintptr_t)VA_MOUSE_DX;
        int32_t dy = *(volatile int32_t *)(uintptr_t)VA_MOUSE_DY;
        g_pan_dx = dx;
        g_pan_dy = dy;
        int invert = *(volatile uint8_t *)(uintptr_t)VA_INVERT_Y != 0;
        g_pan_yaw += g_pan_sign_x * (float)dx * g_look_sens_x;
        /* mouse up (dy < 0) looks up (positive pitch) */
        g_pan_pitch += g_pan_sign_y * (float)(invert ? dy : -dy) * g_look_sens_y;
    } else {
        int32_t rate = *(volatile int32_t *)(uintptr_t)VA_FPS_GLOBAL;
        float decay = (float)pow(0.8, 30.0 / (double)(rate > 0 ? rate : 30));
        g_pan_yaw *= decay;
        g_pan_pitch *= decay;
        if (g_pan_yaw > -0.0005f && g_pan_yaw < 0.0005f) {
            g_pan_yaw = 0.0f;
        }
        if (g_pan_pitch > -0.0005f && g_pan_pitch < 0.0005f) {
            g_pan_pitch = 0.0f;
        }
    }
    g_pan_yaw = clamp_range(g_pan_yaw, g_pan_range_x);
    g_pan_pitch = clamp_range(g_pan_pitch, g_pan_range_y);
}

static float __cdecl cam_pan_x(int which)
{
    float v = ((GameAxisFn)(uintptr_t)0x004F86B0u)(which);
    pan_update();
    g_pan_stick_x = v;
    return v + g_pan_yaw / CAM_A_KX;
}

static float __cdecl cam_pan_y(int which)
{
    float v = ((GameAxisFn)(uintptr_t)0x004F8700u)(which);
    pan_update();
    g_pan_stick_y = v;
    return v + g_pan_pitch / CAM_A_KY;
}

static float __cdecl cam_pan_x_b(int which)
{
    float v = ((GameAxisFn)(uintptr_t)0x004F86B0u)(which);
    pan_update();
    g_pan_stick_x = v;
    return v + g_pan_yaw / CAM_B_KX;
}

static float __cdecl cam_pan_y_b(int which)
{
    float v = ((GameAxisFn)(uintptr_t)0x004F8700u)(which);
    pan_update();
    g_pan_stick_y = v;
    return v + g_pan_pitch / CAM_B_KY;
}

/* [input] pan_level: 0x4FEDC0 rotates inside a frame built from the aim, so
 * on a camera that looks down the yaw turns around a tilted axis. Call it on
 * the level (horizontal) aim with the elevation added to the pitch, then give
 * the result the original length: yaw about the vertical, pitch along the
 * elevation, and the stock aim when both offsets are 0. The sign that makes
 * a positive pitch raise the aim is measured once with the game's function. */
static int g_level_sign;

static void cam_debug_line(char cam, const float *eye, const float *target, float yaw, float pitch,
                           const float *out, double elevation)
{
    if (!g_debug_cam || g_debug_cam_lines >= 20000u) {
        return;
    }
    if (!g_pan_held && g_pan_yaw == 0.0f && g_pan_pitch == 0.0f) {
        return;
    }
    ++g_debug_cam_lines;
    log_line(0, "cam: f=%u %c key=%d d=%d,%d stick=%.3f,%.3f pan=%.4f,%.4f yaw=%.4f pitch=%.4f "
                "elev=%.4f eye=%.1f,%.1f,%.1f aim=%.1f,%.1f,%.1f out=%.1f,%.1f,%.1f",
             *(volatile uint32_t *)(uintptr_t)VA_FRAME_COUNTER, cam, g_pan_held, g_pan_dx, g_pan_dy,
             g_pan_stick_x, g_pan_stick_y, g_pan_yaw, g_pan_pitch, yaw, pitch, elevation, eye[0],
             eye[1], eye[2], target[0] - eye[0], target[1] - eye[1], target[2] - eye[2],
             out[0] - eye[0], out[1] - eye[1], out[2] - eye[2]);
}

static void cam_aim_level_impl(char cam, float *out, const float *target, const float *eye, float yaw,
                               float pitch)
{
    GameAimFn aim = (GameAimFn)(uintptr_t)0x004FEDC0u;
    float v[3];
    float h;
    float len;
    float level[4];
    float res[4];
    double elevation;
    if (g_level_sign == 0) {
        float o[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        float t[4] = {0.0f, 0.0f, 10.0f, 1.0f};
        float r[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        aim(r, t, o, 0.0f, 0.1f);
        g_level_sign = r[1] > 0.0f ? 1 : -1;
        log_line(0, "input: camera level aim, a positive pitch moves the aim %s in y",
                 g_level_sign > 0 ? "up" : "down");
    }
    v[0] = target[0] - eye[0];
    v[1] = target[1] - eye[1];
    v[2] = target[2] - eye[2];
    h = (float)sqrt((double)v[0] * v[0] + (double)v[2] * v[2]);
    len = (float)sqrt((double)h * h + (double)v[1] * v[1]);
    if (h < 0.0001f || len < 0.0001f) {
        float t0[4] = {target[0], target[1], target[2], target[3]};
        aim(out, target, eye, yaw, pitch);
        cam_debug_line(cam, eye, t0, yaw, pitch, out, 0.0);
        return;
    }
    elevation = atan2((double)v[1], (double)h);
    level[0] = eye[0] + v[0];
    level[1] = eye[1];
    level[2] = eye[2] + v[2];
    level[3] = target[3];
    res[3] = out[3];
    aim(res, level, eye, yaw, pitch + (float)(elevation * g_level_sign));
    {
        float t0[3] = {target[0], target[1], target[2]};
        out[0] = eye[0] + (res[0] - eye[0]) * (len / h);
        out[1] = eye[1] + (res[1] - eye[1]) * (len / h);
        out[2] = eye[2] + (res[2] - eye[2]) * (len / h);
        cam_debug_line(cam, eye, t0, yaw, pitch, out, elevation);
    }
}

static void __cdecl cam_aim_level(float *out, const float *target, const float *eye, float yaw,
                                  float pitch)
{
    cam_aim_level_impl('A', out, target, eye, yaw, pitch);
}

static void __cdecl cam_aim_level_b(float *out, const float *target, const float *eye, float yaw,
                                    float pitch)
{
    cam_aim_level_impl('B', out, target, eye, yaw, pitch);
}

static uintptr_t image_base(void);

/* period * rate / 30, rounded up to a power of two for an AND-mask wrap. The
 * wrap only keeps the counter small; it must be a multiple of the sine period
 * or the blink jumps once per wrap (logged when that happens, e.g. 75 Hz). */
static uint32_t mask_wrap(const char *id, int period, int rate)
{
    uint32_t scaled = (uint32_t)((period * rate + 29) / 30);
    uint32_t pow2 = 1;
    while (pow2 < scaled) {
        pow2 <<= 1;
    }
    if (pow2 != scaled || (period * rate) % 30 != 0) {
        log_warn("site %s: wrap %d * %d / 30 is not a power of two; using %u (one jump per wrap)",
                 id, period, rate, pow2);
    }
    return 0x80000000u | (pow2 - 1u);
}

/* The bit pattern of a float, for an immediate MOV of a float constant. */
static uint32_t float_bits(float value)
{
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

static void put_u32(uint8_t *out, uint32_t value)
{
    out[0] = (uint8_t)(value & 0xFFu);
    out[1] = (uint8_t)((value >> 8) & 0xFFu);
    out[2] = (uint8_t)((value >> 16) & 0xFFu);
    out[3] = (uint8_t)((value >> 24) & 0xFFu);
}

/* Where the sites of 2026-12-04 point: a CALL or JMP target, a callback, or a float. */
static const void *stub_rel(Sh4Operand operand)
{
    switch (operand) {
    case SH4_OPERAND_HAUNTING_RAND_CALL:
        return (const void *)&haunting_rand;
    case SH4_OPERAND_HAUNTING_TV_RAND_CALL:
        return (const void *)&haunting_tv_rand;
    case SH4_OPERAND_HAUNTING_PHONE_JMP:
        return (const void *)&haunting_phone_entry;
    case SH4_OPERAND_HAUNTING_DOLLS_JMP:
        return (const void *)&haunting_dolls;
    case SH4_OPERAND_HAUNTING_CLOCK_JMP:
        return (const void *)&haunting_clock;
    case SH4_OPERAND_HAUNTING_SOFA_JMP:
        return (const void *)&haunting_sofa;
    case SH4_OPERAND_WANDERER_CALL:
        return (const void *)&wanderer_state;
    case SH4_OPERAND_LIFT_OPEN_CALL:
        return (const void *)&lift_open;
    case SH4_OPERAND_LIFT_CLOSE_CALL:
        return (const void *)&lift_close;
    case SH4_OPERAND_DRIFT_CALL:
        return (const void *)&object_drift;
    case SH4_OPERAND_TURN_LIMIT_CALL:
        return (const void *)&object_turn;
    case SH4_OPERAND_BLINK_JMP:
        return (const void *)&object_blink;
    case SH4_OPERAND_SHAKE_A_CALL:
        return (const void *)&shake_sign_a;
    case SH4_OPERAND_SHAKE_B_CALL:
        return (const void *)&shake_sign_b;
    case SH4_OPERAND_SHAKE_C_CALL:
        return (const void *)&shake_sign_c;
    case SH4_OPERAND_EVENT_FADE_CALL:
        return (const void *)&event_fade_step;
    case SH4_OPERAND_EYE_CLOSE_CALL:
        return (const void *)&eye_close_count;
    case SH4_OPERAND_OVERLAY_GROW_CALL:
        return (const void *)&overlay_grow;
    case SH4_OPERAND_OVERLAY_SHRINK_CALL:
        return (const void *)&overlay_shrink;
    case SH4_OPERAND_RUMBLE_CALL:
        return (const void *)&rumble_step;
    case SH4_OPERAND_SLERP_20_CALL:
        return (const void *)&slerp_ease_20;
    case SH4_OPERAND_WATER_WHEEL_CALL:
        return (const void *)&water_wheel_angle;
    case SH4_OPERAND_RAND_SLOW_CALL:
        return (const void *)&rand_slow;
    case SH4_OPERAND_DOG_TURN_JMP:
        return (const void *)&dog_turn_entry;
    case SH4_OPERAND_DOG_STEP_SOUND_CALL:
        return (const void *)&dog_step_sound;
    case SH4_OPERAND_GUN_FLASH_CALL:
        return (const void *)&gun_flash_count;
    case SH4_OPERAND_WALTER_FLASH_CALL:
        return (const void *)&walter_flash_count;
    case SH4_OPERAND_CONTACT_COUNT_CALL:
        return (const void *)&contact_count;
    case SH4_OPERAND_FOLLOWER_TICK_CALL:
        return (const void *)&follower_tick;
    case SH4_OPERAND_FINALE_TICK_CALL:
        return (const void *)&finale_tick;
    case SH4_OPERAND_FILTER_STEP_CALL:
        return (const void *)&filter_step;
    case SH4_OPERAND_FADE_SET_CALL:
        return (const void *)&fade_set;
    case SH4_OPERAND_PLAY_RATE_CALL:
        return (const void *)&play_rate;
    default:
        return NULL;
    }
}

static const void *stub_abs(Sh4Operand operand)
{
    switch (operand) {
    case SH4_OPERAND_STREET_CAR_SPAWN_CALLBACK:
        return (const void *)&street_car_spawner;
    case SH4_OPERAND_STREET_PED_SPAWN_CALLBACK:
        return (const void *)&street_ped_spawner;
    case SH4_OPERAND_PASSER_CALLBACK:
        return (const void *)&object_passer;
    case SH4_OPERAND_RUMBLE_LIST_CALLBACK: /* an entry of the free-play tick list, called with no arguments */
        return (const void *)&rumble_step;
    case SH4_OPERAND_DOG_STUCK_DOUBLE: /* FCOMP qword: a double, not one of the floats below */
        return (const void *)&g_dog_stuck;
    case SH4_OPERAND_PARTS_TURN_DOUBLE:
        return (const void *)&g_parts_turn;
    default:
        return NULL;
    }
}

static const volatile float *rate_constant(Sh4Operand operand)
{
    switch (operand) {
    case SH4_OPERAND_SPIN_STEP:
        return &g_spin_step;
    case SH4_OPERAND_FADEOUT_STEP:
        return &g_fadeout_step;
    case SH4_OPERAND_SLIDE_STEP:
        return &g_slide_step;
    case SH4_OPERAND_SWAY_PHASE_STEP:
        return &g_sway_phase;
    case SH4_OPERAND_SWAY_TURN_STEP:
        return &g_sway_turn;
    case SH4_OPERAND_OVERLAY_PHASE_A:
        return &g_overlay_phase_a;
    case SH4_OPERAND_OVERLAY_PHASE_B:
        return &g_overlay_phase_b;
    case SH4_OPERAND_TURN_RAMP:
        return &g_turn_ramp;
    case SH4_OPERAND_FOOT_WEIGHT_30:
        return &g_foot_weight_30;
    case SH4_OPERAND_FOOT_WEIGHT_20:
        return &g_foot_weight_20;
    case SH4_OPERAND_FOOT_STEP:
        return &g_foot_step;
    case SH4_OPERAND_EASE_20:
        return &g_ease_20;
    case SH4_OPERAND_RATE_FLOAT:
        return &g_rate_float;
    case SH4_OPERAND_FIGURE_FADE:
        return &g_figure_fade;
    case SH4_OPERAND_SMOKE_FADE:
        return &g_smoke_fade;
    case SH4_OPERAND_DOG_WEAVE_RUN:
        return &g_dog_weave_run;
    case SH4_OPERAND_DOG_WEAVE_WALK:
        return &g_dog_weave_walk;
    case SH4_OPERAND_DOG_HEAD:
        return &g_dog_head;
    case SH4_OPERAND_DOG_HEAD_NEG:
        return &g_dog_head_neg;
    case SH4_OPERAND_MEDALLION_FLOOR:
        return &g_medallion_floor;
    case SH4_OPERAND_EASE_10:
        return &g_ease_10;
    case SH4_OPERAND_BREATH_DECAY:
        return &g_breath_decay;
    case SH4_OPERAND_HEAD_SHARE:
        return &g_head_share;
    case SH4_OPERAND_HEAD_KEEP:
        return &g_head_keep;
    case SH4_OPERAND_FLAME_FOLLOW:
        return &g_flame_follow;
    case SH4_OPERAND_FLAME_TAIL_30:
        return &g_flame_tail_30;
    case SH4_OPERAND_FLAME_TAIL_35:
        return &g_flame_tail_35;
    case SH4_OPERAND_FLAME_TAIL_40:
        return &g_flame_tail_40;
    default:
        return NULL;
    }
}

void patch_rate_changed(int rate)
{
    site_hits_rate(rate);
    if (rate > 0) {
        g_scene_step = 30.0f / (float)rate;
        spring_rate(rate);
        coverage_rate(rate);
    }
}

void patch_bind_operands(Sh4Site *sites, int count, int rate)
{
    double k;
    if (rate <= 0) {
        rate = 30;
    }
    k = 30.0 / (double)rate;
    g_eye_pulse_step = (float)(SH4_PI / 12.0 * k);
    g_scene_step = (float)k;
    spring_rate(rate);
    coverage_rate(rate);
    g_hp_status_step = (float)(SH4_PI / 32.0 * k);
    g_hp_low_step = (float)(SH4_PI / 8.0 * k);
    g_hp_mid_step = (float)(SH4_PI / 12.0 * k);
    g_turn_step_15 = (float)(1.0 / 15.0 * k);
    g_turn_step_30 = (float)(1.0 / 30.0 * k);
    g_title_pulse_step = (float)(SH4_PI / 30.0 * k);
    {
        double decay = pow(0.9, k);
        g_peep_decay = (float)decay;
        g_peep_gain = (float)(9.0 * 0.015 * (1.0 - decay) / decay);
        g_peep_gain_v = (float)(9.0 * 0.0075 * (1.0 - decay) / decay);
    }
    g_mouse_scale = (float)(1.0 / 24.0 / k);
    g_mouse_scale_neg = (float)(-1.0 / 24.0 / k);
    g_fp_pitch_step = (float)(0.1 * k);
    g_move_gate_09 = (float)(0.9 * k);
    g_move_gate_02 = (float)(0.2 * k);
    g_stance_step = (float)(9.099999 * k);
    g_knock_hold = (rate + 15) / 30 > 0 ? (rate + 15) / 30 : 1;
    g_knock_left = 0;
    g_particle_rate = rate;
    g_particle_acc = 0;

    for (int i = 0; i < count; ++i) {
        Sh4Site *site = &sites[i];
        const volatile float *constant = NULL;
        uint32_t imm = 0;
        switch (site->operand) {
        case SH4_OPERAND_EYE_PULSE_STEP:
            constant = &g_eye_pulse_step;
            break;
        case SH4_OPERAND_SCENE_STEP:
        case SH4_OPERAND_MOTION_STEP: /* [tick] dog_motion: the same 30 / rate */
            constant = &g_scene_step;
            break;
        case SH4_OPERAND_HP_STATUS_STEP:
            constant = &g_hp_status_step;
            break;
        case SH4_OPERAND_HP_LOW_STEP:
            constant = &g_hp_low_step;
            break;
        case SH4_OPERAND_HP_MID_STEP:
            constant = &g_hp_mid_step;
            break;
        case SH4_OPERAND_TURN_STEP_15:
            constant = &g_turn_step_15;
            break;
        case SH4_OPERAND_TURN_STEP_30:
            constant = &g_turn_step_30;
            break;
        case SH4_OPERAND_MOVE_GATE_09:
            constant = &g_move_gate_09;
            break;
        case SH4_OPERAND_MOVE_GATE_02:
            constant = &g_move_gate_02;
            break;
        case SH4_OPERAND_STANCE_STEP:
            constant = &g_stance_step;
            break;
        case SH4_OPERAND_TITLE_PULSE_STEP:
            constant = &g_title_pulse_step;
            break;
        case SH4_OPERAND_PEEP_GAIN:
            constant = &g_peep_gain;
            break;
        case SH4_OPERAND_PEEP_GAIN_V:
            constant = &g_peep_gain_v;
            break;
        case SH4_OPERAND_PEEP_DECAY:
            constant = &g_peep_decay;
            break;
        case SH4_OPERAND_MOUSE_SCALE:
            constant = &g_mouse_scale;
            break;
        case SH4_OPERAND_MOUSE_SCALE_NEG:
            constant = &g_mouse_scale_neg;
            break;
        case SH4_OPERAND_FP_PITCH_STEP:
            constant = &g_fp_pitch_step;
            break;
        case SH4_OPERAND_TITLE_FADE_IN:
            imm = float_bits((float)(2.0 * k));
            break;
        case SH4_OPERAND_TITLE_FADE_FAST:
            imm = float_bits((float)(6.0 * k));
            break;
        case SH4_OPERAND_TITLE_PARTICLE_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&title_particles_fenced - next);
            break;
        }
        case SH4_OPERAND_STREET_CAR_CALLBACK:
            imm = (uint32_t)(uintptr_t)&street_car_fenced;
            break;
        case SH4_OPERAND_STREET_PED_CALLBACK:
            imm = (uint32_t)(uintptr_t)&street_ped_fenced;
            break;
        case SH4_OPERAND_CAM_PAN_X_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&cam_pan_x - next);
            break;
        }
        case SH4_OPERAND_CAM_PAN_Y_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&cam_pan_y - next);
            break;
        }
        case SH4_OPERAND_CAM_PAN_X_CALL_B: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&cam_pan_x_b - next);
            break;
        }
        case SH4_OPERAND_CAM_PAN_Y_CALL_B: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&cam_pan_y_b - next);
            break;
        }
        case SH4_OPERAND_CAM_LEVEL_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&cam_aim_level - next);
            break;
        }
        case SH4_OPERAND_CAM_LEVEL_CALL_B: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&cam_aim_level_b - next);
            break;
        }
        case SH4_OPERAND_FP_LOOK_INPUT_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&fp_look_input - next);
            break;
        }
        case SH4_OPERAND_TITLE_PARTICLE_LIFE_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&title_particle_fps - next);
            break;
        }
        case SH4_OPERAND_CANDLE_FRAME_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&candle_place_frame - next);
            break;
        }
        case SH4_OPERAND_LOAD_NODE_POOL_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&load_node_pool - next);
            break;
        }
        case SH4_OPERAND_LOAD_LINK_POOL_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&load_link_pool - next);
            break;
        }
        case SH4_OPERAND_FLAME_CANDLE_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&flame_candle_next - next);
            break;
        }
        case SH4_OPERAND_VOICE_POSITION_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&voice_position - next);
            break;
        }
        case SH4_OPERAND_GHOST_ROLL_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&ghost_roll - next);
            break;
        }
        case SH4_OPERAND_FLAME_SCENE_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&flame_scene_step - next);
            break;
        }
        case SH4_OPERAND_FLAME_ENTITY_JMP: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&flame_entity_entry - next);
            break;
        }
        case SH4_OPERAND_GIANT_HEAD_JMP: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&giant_head_entry - next);
            break;
        }
        case SH4_OPERAND_EILEEN_ENTRY_JMP: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&eileen_entry - next);
            break;
        }
        case SH4_OPERAND_EILEEN_HEALTH_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&eileen_health - next);
            break;
        }
        case SH4_OPERAND_EILEEN_MOVE_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&eileen_move - next);
            break;
        }
        case SH4_OPERAND_SPRING_ENTRY_JMP: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&spring_entry - next);
            break;
        }
        case SH4_OPERAND_SPRING_DECAY:
            constant = &g_spring_decay;
            break;
        case SH4_OPERAND_SPRING_FOLLOW:
            constant = &g_spring_follow;
            break;
        case SH4_OPERAND_SLUG_RAMP:
            constant = &g_slug_ramp;
            break;
        case SH4_OPERAND_SLUG_TAIL_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&slug_tail - next);
            break;
        }
        case SH4_OPERAND_SLUG_TURN_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&slug_turn - next);
            break;
        }
        case SH4_OPERAND_ENEMY_ROLL_MID_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&enemy_roll_mid - next);
            break;
        }
        case SH4_OPERAND_CRAWLER_FOLLOW_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&crawler_follow - next);
            break;
        }
        case SH4_OPERAND_HAUNTING_AGE_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&haunting_age - next);
            break;
        }
        case SH4_OPERAND_HAUNTING_HOP_JMP: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&haunting_hop_entry - next);
            break;
        }
        case SH4_OPERAND_HAUNTING_AWAY_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&haunting_away - next);
            break;
        }
        case SH4_OPERAND_KNOCK_WIDTH_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&knock_width - next);
            break;
        }
        case SH4_OPERAND_ANIM_BASE:
            /* [0xED57DC] -> [g_anim_base] (always 256, the 30 Hz step) */
            imm = (uint32_t)(uintptr_t)&g_anim_base;
            break;
        case SH4_OPERAND_ANIM_PRE_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&anim_pre_step - next);
            break;
        }
        case SH4_OPERAND_ANIM_ADD_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&anim_add_delta - next);
            break;
        }
        case SH4_OPERAND_ANIM_STEP_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&anim_step_b - next);
            break;
        }
        case SH4_OPERAND_FADE_SPEED_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&fade_speed_ftol - next);
            break;
        }
        case SH4_OPERAND_SCENE_LERP_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&scene_lerp - next);
            break;
        }
        case SH4_OPERAND_QUICKSAVE_LABEL_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&quicksave_label_thunk - next);
            break;
        }
        case SH4_OPERAND_QUICKLOAD_CONFIRM_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&quickload_confirm_thunk - next);
            break;
        }
        case SH4_OPERAND_SCENE_SLERP_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&scene_slerp - next);
            break;
        }
        case SH4_OPERAND_SCENE_SLERP16_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&scene_slerp16 - next);
            break;
        }
        case SH4_OPERAND_FADE_STEP_CALL: {
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&fade_step - next);
            break;
        }
        case SH4_OPERAND_KNOCK_SHOWN:
            /* FILD dword [0x010A57D0] -> FILD dword [g_knock_shown] */
            imm = (uint32_t)(uintptr_t)&g_knock_shown;
            break;
        case SH4_OPERAND_CLIP_FPS_CALL: {
            /* CALL 0x55AE50 (fps) used as clip frames per second: always 30 */
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&title_particle_fps - next);
            break;
        }
        case SH4_OPERAND_CLIP_SECONDS_CALL: {
            /* rel32 of the CALL: target - address of the next instruction */
            uintptr_t next = image_base() + site->rva + 4u;
            imm = (uint32_t)((uintptr_t)&clip_seconds_per_frame - next);
            break;
        }
        case SH4_OPERAND_HP_STATUS_WRAP:
            imm = mask_wrap(site->id, 64, rate);
            break;
        case SH4_OPERAND_HP_LOW_WRAP:
            imm = mask_wrap(site->id, 16, rate);
            break;
        case SH4_OPERAND_HP_MID_WRAP:
            imm = (uint32_t)((24 * rate + 15) / 30);
            break;
        case SH4_OPERAND_IDLE_TICKS:
            imm = (uint32_t)((540 * rate + 15) / 30);
            break;
        case SH4_OPERAND_MEDALLION_FLOOR_IMM:
            imm = float_bits((float)(0.01 * k));
            break;
        default: {
            const void *rel = stub_rel(site->operand);
            const void *callback = stub_abs(site->operand);
            constant = rate_constant(site->operand);
            if (rel != NULL) {
                imm = (uint32_t)((uintptr_t)rel - (image_base() + site->rva + 4u));
            } else if (callback != NULL) {
                imm = (uint32_t)(uintptr_t)callback;
            } else if (constant == NULL) {
                continue;
            }
            break;
        }
        }
        if (constant != NULL) {
            put_u32(site->patched, (uint32_t)(uintptr_t)constant);
            log_line(1, "site %-22s operand -> DLL 0x%08X = %.7f (rate %d)", site->id,
                     (unsigned)(uintptr_t)constant, *constant, rate);
        } else {
            put_u32(site->patched, imm);
            log_line(1, "site %-22s immediate -> 0x%08X (rate %d)", site->id, imm, rate);
        }
    }
}

static uintptr_t image_base(void)
{
    return (uintptr_t)GetModuleHandleW(NULL);
}

static void hex_bytes(char *out, size_t capacity, const uint8_t *bytes, int width)
{
    size_t used = 0;

    if (capacity == 0) {
        return;
    }
    for (int i = 0; i < width; ++i) {
        int written = _snprintf_s(out + used, capacity - used, _TRUNCATE,
                                  i == 0 ? "%02X" : " %02X", (unsigned)bytes[i]);
        if (written < 0) {
            used = capacity - 1;
            break;
        }
        used += (size_t)written;
    }
    out[used < capacity ? used : capacity - 1] = '\0';
}

static void *page_base(void *address)
{
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    return (void *)((uintptr_t)address & ~(uintptr_t)(info.dwPageSize - 1));
}

static size_t page_span(void *address, size_t length)
{
    return length + ((uintptr_t)address - (uintptr_t)page_base(address));
}

static int protect_range(void *address, size_t length, DWORD protection, DWORD *old)
{
    return VirtualProtect(page_base(address), page_span(address, length), protection, old) != 0;
}

static const char *knob_name(int knob)
{
    switch (knob) {
    case SH4_KNOB_PRESENT_FPS:
        return "present_fps";
    case SH4_KNOB_FPS_GLOBAL:
        return "fps_global";
    case SH4_KNOB_LEGACY_130:
        return "legacy_130";
    case SH4_KNOB_ANIM_FPS:
        return "anim_fps";
    case SH4_KNOB_WINDOW_LOOK:
        return "window_look";
    case SH4_KNOB_TICK_FADE:
        return "tick_fade";
    case SH4_KNOB_TICK_GATES:
        return "tick_gates";
    case SH4_KNOB_TICK_STEP_RAMP:
        return "tick_step_ramp";
    case SH4_KNOB_TICK_FP_BOB:
        return "tick_fp_bob";
    case SH4_KNOB_INTERP_CAMERA:
        return "interp_camera";
    case SH4_KNOB_DEV_SKIP_INTRO:
        return "dev_skip_intro";
    case SH4_KNOB_TICK_DIALOGUE:
        return "tick_dialogue";
    case SH4_KNOB_TICK_EYE:
        return "tick_eye";
    case SH4_KNOB_TICK_HP_BAR:
        return "tick_hp_bar";
    case SH4_KNOB_TICK_TURN:
        return "tick_turn";
    case SH4_KNOB_TICK_CLIP_TIME:
        return "tick_clip_time";
    case SH4_KNOB_TICK_TITLE:
        return "tick_title";
    case SH4_KNOB_TICK_STREET:
        return "tick_street";
    case SH4_KNOB_TICK_PEEPHOLE:
        return "tick_peephole";
    case SH4_KNOB_TICK_MOUSE:
        return "tick_mouse";
    case SH4_KNOB_INPUT_MOUSE_LOOK:
        return "input_mouse_look";
    case SH4_KNOB_INPUT_MOUSE_PAN:
        return "input_mouse_pan";
    case SH4_KNOB_INPUT_PAN_LEVEL:
        return "input_pan_level";
    case SH4_KNOB_TICK_MOVE:
        return "tick_move";
    case SH4_KNOB_TICK_KNOCK:
        return "tick_knock";
    case SH4_KNOB_TICK_ANIM_STEP:
        return "tick_anim_step";
    case SH4_KNOB_TICK_SCREEN_FADE:
        return "tick_screen_fade";
    case SH4_KNOB_TICK_SCENE_JUMP:
        return "tick_scene_jump";
    case SH4_KNOB_TICK_SCENE_SPEED:
        return "tick_scene_speed";
    case SH4_KNOB_TICK_DOG_MOTION:
        return "tick_dog_motion";
    case SH4_KNOB_TICK_DOG_ATTACK:
        return "tick_dog_attack";
    case SH4_KNOB_CANDLE:
        return "candle";
    case SH4_KNOB_LOAD_MEMORY:
        return "load_memory";
    case SH4_KNOB_DEV_QUICKSAVE_LABEL:
        return "dev_quicksave_label";
    case SH4_KNOB_DEV_QUICKLOAD:
        return "dev_quickload";
    case SH4_KNOB_TICK_FLAME:
        return "tick_flame";
    case SH4_KNOB_TICK_GHOST_ATTACK:
        return "tick_ghost_attack";
    case SH4_KNOB_TICK_VOICE_SYNC:
        return "tick_voice_sync";
    case SH4_KNOB_TICK_WALL_ATTACK:
        return "tick_wall_attack";
    case SH4_KNOB_TICK_SPRING:
        return "tick_spring";
    case SH4_KNOB_TICK_SLUG:
        return "tick_slug";
    case SH4_KNOB_TICK_GIANT_HEAD:
        return "tick_giant_head";
    case SH4_KNOB_TICK_EILEEN:
        return "tick_eileen";
    case SH4_KNOB_TICK_ENEMY_ROLLS:
        return "tick_enemy_rolls";
    case SH4_KNOB_TICK_CRAWLER:
        return "tick_crawler";
    case SH4_KNOB_TICK_HAUNTING:
        return "tick_haunting";
    case SH4_KNOB_TICK_STREET_SPAWN:
        return "tick_street_spawn";
    case SH4_KNOB_TICK_WANDERER:
        return "tick_wanderer";
    case SH4_KNOB_TICK_OBJECTS:
        return "tick_objects";
    case SH4_KNOB_TICK_EFFECTS:
        return "tick_effects";
    case SH4_KNOB_TICK_CROSSFADE:
        return "tick_crossfade";
    case SH4_KNOB_TICK_RUMBLE:
        return "tick_rumble";
    case SH4_KNOB_TICK_APPROACH:
        return "tick_approach";
    case SH4_KNOB_TICK_EILEEN_POSE:
        return "tick_eileen_pose";
    case SH4_KNOB_TICK_DOGS:
        return "tick_dogs";
    case SH4_KNOB_TICK_GRAB:
        return "tick_grab";
    case SH4_KNOB_TICK_MEDALLION:
        return "tick_medallion";
    case SH4_KNOB_TICK_LOOK_AT:
        return "tick_look_at";
    case SH4_KNOB_TICK_CAMERA:
        return "tick_camera";
    case SH4_KNOB_TICK_HENRY:
        return "tick_henry";
    case SH4_KNOB_TICK_WALKERS:
        return "tick_walkers";
    case SH4_KNOB_TICK_PLAY_TIME:
        return "tick_play_time";
    default:
        return "none";
    }
}

const char *patch_knob_name(int knob)
{
    return knob_name(knob);
}

void patch_apply(Sh4Site *sites, int count, Sh4PatchSummary *summary)
{
    uintptr_t base = image_base();
    int verified[SH4_SITE_COUNT];
    int group_failed[SH4_KNOB_COUNT];

    memset(summary, 0, sizeof(*summary));
    memset(verified, 0, sizeof(verified));
    memset(group_failed, 0, sizeof(group_failed));
    g_applied_count = 0;

    log_line(1, "image base 0x%08X (data/sites.json assumes 0x%08X)", (unsigned)base,
             (unsigned)SH4_IMAGE_BASE);

    /* Pass 1: verify every site, enabled or not. Reading is always safe; only
     * writing is gated. */
    for (int i = 0; i < count; ++i) {
        Sh4Site *site = &sites[i];
        uint8_t *address = (uint8_t *)(base + site->rva);
        char original[32];
        char found[32];

        ++summary->total;

        if (memcmp(address, site->original, site->width) != 0) {
            ++summary->verify_failed;
            hex_bytes(original, sizeof(original), site->original, site->width);
            hex_bytes(found, sizeof(found), address, site->width);
            log_warn("site %s verify-failed VA 0x%08X expected %s found %s", site->id,
                     (unsigned)(base + site->rva), original, found);
            continue;
        }

        ++summary->verified;
        verified[i] = 1;
    }

    /* A knob is one decision: if any site in the group no longer matches, do not
     * half-apply the group. The failure is already logged above. */
    for (int i = 0; i < count; ++i) {
        if (sites[i].enabled && !verified[i] && sites[i].knob > SH4_KNOB_NONE &&
            sites[i].knob < SH4_KNOB_COUNT) {
            group_failed[sites[i].knob] = 1;
        }
    }
    for (int knob = SH4_KNOB_PRESENT_FPS; knob < SH4_KNOB_COUNT; ++knob) {
        if (group_failed[knob]) {
            log_warn("knobs: the %s group is not applied because one of its sites failed "
                     "verification", knob_name(knob));
        }
    }

    /* Pass 2: write only what is enabled and whole. */
    for (int i = 0; i < count; ++i) {
        Sh4Site *site = &sites[i];
        uint8_t *address = (uint8_t *)(base + site->rva);
        char original[32];
        char patched[32];

        if (!site->enabled) {
            ++summary->disabled;
            hex_bytes(original, sizeof(original), site->original, site->width);
            if (verified[i]) {
                log_line(1, "site %-22s ok    VA 0x%08X  %s (disabled)", site->id,
                         (unsigned)(base + site->rva), original);
            } else {
                log_line(1, "site %-22s verify-failed VA 0x%08X  %s (disabled)", site->id,
                         (unsigned)(base + site->rva), original);
            }
            continue;
        }
        if (!verified[i]) {
            continue;
        }
        if (site->knob > SH4_KNOB_NONE && site->knob < SH4_KNOB_COUNT &&
            group_failed[site->knob]) {
            ++summary->blocked;
            hex_bytes(original, sizeof(original), site->original, site->width);
            log_line(1, "site %-22s blocked VA 0x%08X  %s (group verify-failed)", site->id,
                     (unsigned)(base + site->rva), original);
            continue;
        }

        {
            DWORD old_protection = 0;
            DWORD ignored = 0;

            if (!protect_range(address, site->width, PAGE_EXECUTE_READWRITE, &old_protection)) {
                ++summary->write_failed;
                log_warn("site %s write-failed: VirtualProtect error %lu", site->id, GetLastError());
                continue;
            }

            memcpy(address, site->patched, site->width);
            protect_range(address, site->width, old_protection, &ignored);
            FlushInstructionCache(GetCurrentProcess(), address, site->width);
        }

        if (g_applied_count < (int)(sizeof(g_applied) / sizeof(g_applied[0]))) {
            AppliedSite *record = &g_applied[g_applied_count++];
            record->address = address;
            record->width = site->width;
            memcpy(record->original, site->original, site->width);
        }

        ++summary->applied;
        hex_bytes(original, sizeof(original), site->original, site->width);
        hex_bytes(patched, sizeof(patched), site->patched, site->width);
        log_line(1, "site %-22s ok    VA 0x%08X  %s -> %s", site->id,
                 (unsigned)(base + site->rva), original, patched);
    }
}

void patch_restore(void)
{
    int restored = 0;

    for (int i = g_applied_count - 1; i >= 0; --i) {
        AppliedSite *record = &g_applied[i];
        DWORD old_protection = 0;
        DWORD ignored = 0;

        if (!protect_range(record->address, record->width, PAGE_EXECUTE_READWRITE, &old_protection)) {
            log_warn("restore: VirtualProtect failed at %p", (void *)record->address);
            continue;
        }
        memcpy(record->address, record->original, record->width);
        protect_range(record->address, record->width, old_protection, &ignored);
        FlushInstructionCache(GetCurrentProcess(), record->address, record->width);
        ++restored;
    }

    g_applied_count = 0;
    if (restored > 0) {
        log_line(0, "restore: %d site(s) restored", restored);
    }
}

int patch_set(const Sh4Site *site, int patched)
{
    uint8_t *address = (uint8_t *)(image_base() + site->rva);
    const uint8_t *want = patched ? site->patched : site->original;
    DWORD old_protection = 0;
    DWORD ignored = 0;

    if (memcmp(address, site->original, site->width) != 0 &&
        memcmp(address, site->patched, site->width) != 0) {
        log_warn("site %s: live bytes are neither original nor patched; not switched", site->id);
        return 0;
    }
    if (memcmp(address, want, site->width) == 0) {
        return 1;
    }
    if (!protect_range(address, site->width, PAGE_EXECUTE_READWRITE, &old_protection)) {
        log_warn("site %s: VirtualProtect error %lu; not switched", site->id, GetLastError());
        return 0;
    }
    memcpy(address, want, site->width);
    protect_range(address, site->width, old_protection, &ignored);
    FlushInstructionCache(GetCurrentProcess(), address, site->width);
    return 1;
}
