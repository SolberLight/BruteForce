/*
 * The mouse-look hook in recomp_manual.c (sub_0011E570_enter) on a synthetic
 * guest frame: sub_001332A0's yaw and pitch, its frame time, a character and
 * its class turn rate. The mouse layer is stubbed, so the movement is exact.
 * Checks that the hook adds the movement as a turn of
 * BRUTEFORCE_MOUSE_DEGREES per count over the frame, keeps the game's own
 * stick values, and leaves everything alone for another caller, with direct
 * look off, with no movement, and with a frame time or turn rate out of range.
 */
#include <windows.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kernel.h"
#include "nv2a_backend.h"
#include "xbox_memory_layout.h"
#define RECOMP_GENERATED_CODE
#include "recomp_types.h"

#define GUEST_SIZE 0x00800000u
#define STACK 0x00200000u          /* the return address; the frame is +4 */
#define CHARACTER 0x00300000u
#define CLASS 0x00310000u
#define RETURN_FROM_LOOK 0x0013404Bu
#define PI 3.14159265358979323846

RECOMP_TLS uint32_t g_eax, g_ecx, g_edx, g_esp;
RECOMP_TLS uint32_t g_ebx, g_ebp, g_esi, g_edi, g_eflags;
RECOMP_TLS uint32_t g_fs_base, g_seh_ebp, g_mxcsr;
RECOMP_TLS int g_df, g_fp_top, g_fp_cmp;
RECOMP_TLS uint16_t g_fp_control_word, g_fp_cc;
RECOMP_TLS double g_fp_stack[8];
RECOMP_TLS RecompXmm g_xmm0, g_xmm1, g_xmm2, g_xmm3;
RECOMP_TLS RecompXmm g_xmm4, g_xmm5, g_xmm6, g_xmm7;
RECOMP_TLS RecompMmx g_mm0, g_mm1, g_mm2, g_mm3;
RECOMP_TLS RecompMmx g_mm4, g_mm5, g_mm6, g_mm7;
volatile uint32_t g_icall_trace[ICALL_TRACE_SIZE], g_icall_trace_idx;
volatile uint64_t g_icall_count;
uint32_t g_xbox_code_lo = 0x00010000u, g_xbox_code_hi = 0x00300000u;
ptrdiff_t g_xbox_mem_offset;

static uint8_t *guest;
static int direct_on, takes;
static double take_dx, take_dy;

void sub_0011E570_enter(void);
void sub_0006EE30_gen(void) {}
void sub_00372180_gen(void) {}
void sub_00377F80_gen(void) {}
ptrdiff_t xbox_GetMemoryOffset(void) { return (ptrdiff_t)guest; }
void nv2a_pb_set_semaphore_target(uint32_t value) { (void)value; }
int xbox_IrqSafePointsStrict(void) { return 0; }
int xbox_IrqlCurrent(void) { return 0; }
unsigned long xbox_DispatchGateOwner(void) { return 0; }
uint32_t xbox_GetConnectedInterrupt(uint32_t value) { (void)value; return 0; }
int xbox_KeRegisterTitleEvent(uint32_t value) { (void)value; return 0; }
int xbox_Nv2aGraphAcknowledgeTrap(uint32_t a, uint32_t b) { (void)a; (void)b; return 0; }
void xbox_Nv2aGraphCompleteTrap(void) {}
int xbox_Nv2aPfbFlushWaitEnabled(void) { return 0; }
int xbox_Nv2aPfbFlushWait(void) { return 0; }
int xbox_Nv2aIdleWaitEnabled(void) { return 0; }
void xbox_Nv2aIdleWake(void) {}
int xbox_Nv2aSegmentsEnabled(void) { return 0; }
void xbox_Nv2aPublishPut(uint32_t put, uint32_t caller) { (void)put; (void)caller; }
volatile uint32_t *xbox_Nv2aRegPtr(uint32_t value) { (void)value; return NULL; }
recomp_func_t recomp_lookup_kernel(uint32_t value) { (void)value; return NULL; }
recomp_func_t recomp_lookup(uint32_t value) { (void)value; return NULL; }

int mkb_look_direct(void) { return direct_on; }
int mkb_take_look(double *dx, double *dy)
{
    takes++;
    *dx = direct_on ? take_dx : 0.0;
    *dy = direct_on ? take_dy : 0.0;
    take_dx = take_dy = 0.0;
    return direct_on;
}

static int failures, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; \
    printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void put32(uint32_t va, uint32_t value) { memcpy(guest + va, &value, 4); }
static void putf(uint32_t va, float value) { memcpy(guest + va, &value, 4); }
static float getf(uint32_t va) { float v; memcpy(&v, guest + va, 4); return v; }

/* A frame as sub_001332A0 has it when it calls sub_0011E570. */
static void frame(uint32_t ret, float yaw, float pitch, float seconds, float rate)
{
    put32(STACK, ret);
    putf(STACK + 4u + 0x1Cu, yaw);
    putf(STACK + 4u + 0x18u, pitch);
    putf(STACK + 4u + 0x74u, seconds);
    put32(CHARACTER + 0x0Cu, CLASS);
    putf(CLASS + 0x2D0u, rate);
    g_esp = STACK;
    g_ecx = CHARACTER;
}

static int close_to(double a, double b) { return fabs(a - b) <= 1e-5 * (fabs(b) + 1e-3); }

int main(void)
{
    const double degrees = 0.1;            /* BRUTEFORCE_MOUSE_DEGREES below */
    const double rad = degrees * PI / 180.0, rate = PI / 2.0, dt = 1.0 / 60.0;
    double want;

    guest = VirtualAlloc(NULL, GUEST_SIZE, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!guest) { printf("no guest memory\n"); return 2; }
    _putenv("BRUTEFORCE_MOUSE_DEGREES=0.1");

    /* Direct look off: nothing taken, nothing changed. */
    direct_on = 0; take_dx = 10.0;
    frame(RETURN_FROM_LOOK, 0.25f, -0.5f, (float)dt, (float)rate);
    sub_0011E570_enter();
    CHECK(takes == 0 && getf(STACK + 0x20u) == 0.25f && getf(STACK + 0x1Cu) == -0.5f,
          "off: takes %d yaw %g pitch %g", takes, getf(STACK + 0x20u), getf(STACK + 0x1Cu));

    /* Another caller (sub_00120290): the movement is left for the look code. */
    direct_on = 1; take_dx = 10.0; take_dy = 0.0;
    frame(0x00120300u, 0.25f, -0.5f, (float)dt, (float)rate);
    sub_0011E570_enter();
    CHECK(takes == 0 && getf(STACK + 0x20u) == 0.25f, "other caller: takes %d yaw %g",
          takes, getf(STACK + 0x20u));

    /* Right by 10 counts: yaw goes negative (the game's right) by the turn
     * that 10 x 0.1 degrees is over this frame at this rate, added to the
     * stick's 0.25. */
    frame(RETURN_FROM_LOOK, 0.25f, -0.5f, (float)dt, (float)rate);
    sub_0011E570_enter();
    want = 0.25 - 10.0 * rad / (rate * dt);
    CHECK(takes == 1 && close_to(getf(STACK + 0x20u), want) && getf(STACK + 0x1Cu) == -0.5f,
          "right: yaw %.6f want %.6f pitch %g", getf(STACK + 0x20u), want, getf(STACK + 0x1Cu));
    /* The game then turns rate x yaw for dt: exactly the mouse's turn. */
    CHECK(close_to((0.25 - getf(STACK + 0x20u)) * rate * dt, 10.0 * rad),
          "right: turn %.8f rad, want %.8f", (0.25 - getf(STACK + 0x20u)) * rate * dt, 10.0 * rad);

    /* Up by 4 counts at 30 fps: pitch rises; sub_0011E840 adds
     * pitch x rate x dt / 2, so that is 4 x 0.1 degrees. */
    take_dx = 0.0; take_dy = 4.0;
    frame(RETURN_FROM_LOOK, 0.0f, 0.0f, (float)(2.0 * dt), (float)rate);
    sub_0011E570_enter();
    CHECK(getf(STACK + 0x20u) == 0.0f, "up: yaw %g", getf(STACK + 0x20u));
    CHECK(close_to(getf(STACK + 0x1Cu) * rate * 2.0 * dt * 0.5, 4.0 * rad),
          "up: pitch turn %.8f rad, want %.8f", getf(STACK + 0x1Cu) * rate * 2.0 * dt * 0.5,
          4.0 * rad);

    /* No movement: unchanged. */
    frame(RETURN_FROM_LOOK, 0.75f, 0.5f, (float)dt, (float)rate);
    sub_0011E570_enter();
    CHECK(getf(STACK + 0x20u) == 0.75f && getf(STACK + 0x1Cu) == 0.5f, "still: changed");

    /* A frame time or a turn rate out of range: unchanged. */
    take_dx = 5.0;
    frame(RETURN_FROM_LOOK, 0.75f, 0.5f, 0.0f, (float)rate);
    sub_0011E570_enter();
    CHECK(getf(STACK + 0x20u) == 0.75f, "zero frame time: yaw %g", getf(STACK + 0x20u));
    take_dx = 5.0;
    frame(RETURN_FROM_LOOK, 0.75f, 0.5f, (float)dt, 0.0f);
    sub_0011E570_enter();
    CHECK(getf(STACK + 0x20u) == 0.75f, "zero turn rate: yaw %g", getf(STACK + 0x20u));
    take_dx = 5.0;
    frame(RETURN_FROM_LOOK, 0.75f, 0.5f, (float)dt, NAN);
    sub_0011E570_enter();
    CHECK(getf(STACK + 0x20u) == 0.75f, "NaN turn rate: yaw %g", getf(STACK + 0x20u));

    printf("mouse_look: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
