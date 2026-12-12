#include <windows.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kernel.h"
#include "nv2a_backend.h"
#include "xbox_memory_layout.h"
#include "perf_counters.h"

#define DEVICE_GLOBAL 0x0037DD88u
#define DEVICE_A 0x0037D000u
#define DEVICE_B 0x0037D100u
#define SEMAPHORE_A 0x80001000u
#define SEMAPHORE_B 0x80002000u
#define LOW_SEMAPHORE 0x0037D200u
#define GUEST_RETURN 0x0037D300u
#define INTERRUPT 0x0037D400u
#define MINIPORT (DEVICE_A + 0x17C8u)
#define FENCE_EVENT (DEVICE_A + 0x196Cu)
#define DAC_RAMP 0x0037F000u
#define DAC_RAMP_BYTES (256u * 3u)
#define THREADS 8
#define ITERATIONS 200

RECOMP_TLS uint32_t g_eax, g_ecx, g_edx, g_esp;
RECOMP_TLS uint32_t g_ebx, g_ebp, g_esi, g_edi;
RECOMP_TLS uint32_t g_eflags;
static uint8_t *guest;
static volatile LONG target;
static volatile LONG calls;
static volatile LONG event_calls, acknowledged, completed, generated;
static volatile LONG pfb_wait_calls;
static volatile uint32_t pfb_register;
static uint32_t published_put, published_caller;
static int segments_enabled, publish_calls;
static uint32_t connected_interrupt;
static int acknowledge_result, pfb_wait_enabled;

void sub_00371AB0_enter(void);
void sub_0037834E_enter(void);
void sub_00372180(void);
void sub_00371FA0_store32(uint32_t address, uint32_t value);
void sub_00372050_store32(uint32_t address, uint32_t value);
void sub_00377F80(void);
void recomp_icall_fail_log(uint32_t va);

/* recomp_manual.c's mouse-look hook; mouse_look_test covers it. */
int mkb_look_direct(void) { return 0; }
int mkb_take_look(double *dx, double *dy) { *dx = *dy = 0.0; return 0; }
ptrdiff_t xbox_GetMemoryOffset(void)
{
    return (ptrdiff_t)guest;
}

void nv2a_pb_set_semaphore_target(uint32_t va)
{
    InterlockedExchange(&target, (LONG)va);
    InterlockedIncrement(&calls);
}

int xbox_IrqSafePointsStrict(void)
{
    return 0;
}

int xbox_IrqlCurrent(void)
{
    return 0;
}

unsigned long xbox_DispatchGateOwner(void)
{
    return 0;
}

uint32_t xbox_GetConnectedInterrupt(uint32_t vector)
{
    return vector == 3 ? connected_interrupt : 0;
}

int xbox_KeRegisterTitleEvent(uint32_t va)
{
    if (va != FENCE_EVENT)
        abort();
    InterlockedIncrement(&event_calls);
    return 1;
}

int xbox_Nv2aGraphAcknowledgeTrap(uint32_t context, uint32_t data)
{
    if (context != MINIPORT || data != 5)
        abort();
    InterlockedIncrement(&acknowledged);
    return acknowledge_result;
}

void xbox_Nv2aGraphCompleteTrap(void)
{
    if (generated != 1)
        abort();
    InterlockedIncrement(&completed);
}

void sub_00372180_gen(void)
{
    InterlockedIncrement(&generated);
    g_esp += 4;
}

void sub_0006EE30_gen(void) {}

int xbox_Nv2aPfbFlushWaitEnabled(void)
{
    return pfb_wait_enabled;
}

int xbox_Nv2aIdleWaitEnabled(void)
{
    return 0;
}

void xbox_Nv2aIdleWake(void)
{
    abort();
}

int xbox_Nv2aSegmentsEnabled(void)
{
    return segments_enabled;
}

void xbox_Nv2aPublishPut(uint32_t put, uint32_t caller)
{
    published_put = put;
    published_caller = caller;
    publish_calls++;
}

int xbox_Nv2aPfbFlushWait(void)
{
    if (!(pfb_register & 0x10000u))
        abort();
    InterlockedAnd((volatile LONG *)&pfb_register, ~(LONG)0x10000u);
    InterlockedIncrement(&pfb_wait_calls);
    return 1;
}

volatile uint32_t *xbox_Nv2aRegPtr(uint32_t offset)
{
    return offset == 0x100410u ? &pfb_register : NULL;
}

void sub_00377F80_gen(void)
{
    if (completed)
        abort();
    InterlockedIncrement(&generated);
    g_esp += 12;
}

static void put32(uint32_t va, uint32_t value)
{
    *(uint32_t *)(guest + va) = value;
}

static int initialize(void)
{
    SIZE_T size = (SIZE_T)XBOX_CONTIG_BASE + XBOX_CONTIG_SIZE;
    guest = VirtualAlloc(NULL, size, MEM_RESERVE, PAGE_NOACCESS);
    if (guest == NULL ||
        VirtualAlloc(guest + 0x00370000u, 0x10000u, MEM_COMMIT, PAGE_READWRITE) == NULL ||
        VirtualAlloc(guest + XBOX_CONTIG_BASE, 0x10000u, MEM_COMMIT, PAGE_READWRITE) == NULL) {
        fprintf(stderr, "Cannot allocate synthetic guest memory (Windows error %lu)\n",
                (unsigned long)GetLastError());
        return 0;
    }
    put32(DEVICE_GLOBAL, DEVICE_A);
    put32(DEVICE_A + 0x30u, SEMAPHORE_A);
    put32(DEVICE_B + 0x30u, SEMAPHORE_A);
    return 1;
}

static DWORD WINAPI register_many(LPVOID unused)
{
    int i;
    (void)unused;
    for (i = 0; i < ITERATIONS; ++i)
        sub_00371AB0_enter();
    return 0;
}

static DWORD WINAPI trace_gamma(LPVOID unused)
{
    (void)unused;
    g_eax = MINIPORT;
    g_edx = DAC_RAMP;
    sub_0037834E_enter();
    return g_eax != MINIPORT || g_edx != DAC_RAMP;
}

static int gamma_test(const char *mode)
{
    uint8_t expected[DAC_RAMP_BYTES];
    HANDLE threads[THREADS];
    uint32_t eax, edx;
    unsigned i;

    if (_putenv_s("BRUTEFORCE_DAC_TRACE",
                  strcmp(mode, "gamma-unset") == 0 ? "" :
                  (strcmp(mode, "gamma-disabled") == 0 ||
                   strcmp(mode, "gamma-disabled-guard") == 0) ? "0" :
                  strcmp(mode, "gamma-invalid-switch") == 0 ? "invalid" : "1") != 0)
        return 2;
    put32(MINIPORT, 0xFD000000u);
    for (i = 0; i < 256u; ++i) {
        expected[i] = (uint8_t)i;
        expected[256u + i] = (uint8_t)(255u - i);
        expected[512u + i] = (uint8_t)(i * 17u + 3u);
    }
    memcpy(guest + DAC_RAMP, expected, sizeof(expected));
    g_eax = MINIPORT;
    g_edx = DAC_RAMP;
    g_ecx = 0x11223344u;
    g_ebx = 0x55667788u;
    g_ebp = 0x10203040u;
    g_esp = 0x50607080u;
    g_esi = 0x90A0B0C0u;
    g_edi = 0xD0E0F000u;
    g_eflags = 0x246u;
    if (strcmp(mode, "gamma-unset") == 0 || strcmp(mode, "gamma-disabled") == 0 ||
        strcmp(mode, "gamma-invalid-miniport") == 0)
        g_eax = 0;
    if (strcmp(mode, "gamma-unset") == 0 || strcmp(mode, "gamma-disabled") == 0)
        g_edx = 0;
    if (strcmp(mode, "gamma-unmapped-ramp") == 0)
        g_edx = 0x00500000u;
    if (strcmp(mode, "gamma-partial-ramp") == 0)
        g_edx = 0x0037FF00u;
    if (strcmp(mode, "gamma-outside-ramp") == 0)
        g_edx = 0x83FFFF00u;
    if (strcmp(mode, "gamma-guarded-ramp") == 0 ||
        strcmp(mode, "gamma-disabled-guard") == 0) {
        DWORD old_protection;
        if (!VirtualProtect(guest + DAC_RAMP, 0x1000u,
                            PAGE_READWRITE | PAGE_GUARD, &old_protection))
            return 2;
    }
    eax = g_eax;
    edx = g_edx;
    if (strcmp(mode, "gamma-concurrent") == 0) {
        for (i = 0; i < THREADS; ++i) {
            threads[i] = CreateThread(NULL, 0, trace_gamma, NULL, 0, NULL);
            if (!threads[i])
                return 2;
        }
        if (WaitForMultipleObjects(THREADS, threads, TRUE, 5000) != WAIT_OBJECT_0)
            return 2;
        for (i = 0; i < THREADS; ++i) {
            DWORD result;
            if (!GetExitCodeThread(threads[i], &result) || result != 0 ||
                !CloseHandle(threads[i]))
                return 2;
        }
    } else {
        sub_0037834E_enter();
    }
    if (strcmp(mode, "gamma-disabled-guard") == 0) {
        MEMORY_BASIC_INFORMATION info;
        DWORD old_protection;
        if (VirtualQuery(guest + DAC_RAMP, &info, sizeof(info)) != sizeof(info) ||
            !(info.Protect & PAGE_GUARD) ||
            !VirtualProtect(guest + DAC_RAMP, 0x1000u, PAGE_READWRITE, &old_protection))
            return 1;
    }
    if (g_eax != eax || g_edx != edx || g_ecx != 0x11223344u ||
        g_ebx != 0x55667788u || g_ebp != 0x10203040u || g_esp != 0x50607080u ||
        g_esi != 0x90A0B0C0u || g_edi != 0xD0E0F000u || g_eflags != 0x246u ||
        *(uint32_t *)(guest + MINIPORT) != 0xFD000000u ||
        memcmp(guest + DAC_RAMP, expected, sizeof(expected)) != 0)
        return 1;
    return 0;
}

int main(int argc, char **argv)
{
    const char *mode = argc == 2 ? argv[1] : "";
    BruteForcePerfCounters perf_counters, reset_counters;
    HANDLE threads[THREADS];
    DWORD old_protection;
    int i;

    SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS);
#if defined(_MSC_VER)
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
    if (!initialize() || _putenv_s("RECOMP_PB_EXEC", "") != 0 ||
        _putenv_s("RECOMP_PGRAPH_IRQ", "") != 0 ||
        _putenv_s("RECOMP_PGRAPH_TRAP", "") != 0)
        return 2;
    if (strcmp(mode, "perf-counters") == 0) {
        const uint64_t expected_calls = (uint64_t)THREADS * ITERATIONS * 4;
        if (_putenv_s("BRUTEFORCE_PERF_COUNTERS", "1") != 0 ||
            _putenv_s("RECOMP_PB_EXEC", "1") != 0 ||
            !bruteforce_perf_counters_init())
            return 2;
        for (i = 0; i < THREADS; ++i) {
            threads[i] = CreateThread(NULL, 0, register_many, NULL, 0, NULL);
            if (threads[i] == NULL)
                return 2;
        }
        if (WaitForMultipleObjects(THREADS, threads, TRUE, 10000) != WAIT_OBJECT_0)
            return 2;
        for (i = 0; i < THREADS; ++i)
            CloseHandle(threads[i]);
        bruteforce_perf_record_pixel_shader_compile(1, 23);
        bruteforce_perf_record_pixel_shader_compile(0, 7);
        bruteforce_perf_counters_take(&perf_counters);
        bruteforce_perf_counters_take(&reset_counters);
        if (perf_counters.guest_word.calls != expected_calls ||
            perf_counters.guest_word.accepted != expected_calls ||
            perf_counters.guest_word.rejected != 0 ||
            perf_counters.guest_word.virtual_queries != expected_calls ||
            perf_counters.guest_word.query_failures != 0 ||
            perf_counters.guest_word.regions != expected_calls ||
            reset_counters.guest_word.calls != 0 ||
            reset_counters.guest_word.virtual_queries != 0 ||
            perf_counters.pixel_shader_compile.calls != 2 ||
            perf_counters.pixel_shader_compile.failures != 1 ||
            perf_counters.pixel_shader_compile.ticks != 30 ||
            reset_counters.pixel_shader_compile.calls != 0 ||
            calls != THREADS * ITERATIONS)
            return 1;
        printf("guest_word performance counters validated: %llu calls\n",
               (unsigned long long)expected_calls);
        return 0;
    }
    if (strncmp(mode, "gamma-", 6) == 0)
        return gamma_test(mode);
    if (strcmp(mode, "store-hook") == 0) {
        if (_putenv_s("BRUTEFORCE_PERF_COUNTERS", "1") != 0 ||
            !bruteforce_perf_counters_init())
            return 2;
        segments_enabled = 1;
        g_esp = GUEST_RETURN;
        put32(g_esp, 0x11111111u);
        put32(g_esp + 4, 0x22222222u);
        sub_00371FA0_store32(0x0037DD80u, 0x1234u);
        sub_00371FA0_store32(0xFD800040u, 0x100u);
        if (*(uint32_t *)(guest + 0x0037DD80u) != 0x1234u ||
            publish_calls != 1 || published_put != 0x100u ||
            published_caller != 0x22222222u)
            return 1;
        sub_00372050_store32(0xFD800040u, 0x200u);
        bruteforce_perf_counters_take(&perf_counters);
        return publish_calls != 2 || published_put != 0x200u ||
               published_caller != 0x11111111u ||
               perf_counters.put[0].site != 0x00371FA0u ||
               perf_counters.put[0].caller != 0x22222222u ||
               perf_counters.put[0].calls != 1 ||
               perf_counters.put[1].site != 0x00372050u ||
               perf_counters.put[1].caller != 0x11111111u ||
               perf_counters.put[1].calls != 1;
    }
    if (strcmp(mode, "pfb-attribution") == 0) {
        static const struct {
            uint32_t site, stack_offset, caller;
        } cases[] = {
            {0x00371FBCu, 8, 0x12345678u},
            {0x0037206Bu, 4, 0x23456789u},
            {0x00371D85u, 20, 0x3456789Au},
            {0x00371DABu, 20, 0x456789ABu},
            {0x003780E6u, 48, 0x56789ABCu},
        };
        size_t index;
        if (_putenv_s("BRUTEFORCE_PERF_COUNTERS", "1") != 0 ||
            !bruteforce_perf_counters_init())
            return 2;
        pfb_wait_enabled = 1;
        put32(MINIPORT, 0xFD000000u);
        for (index = 0; index < sizeof(cases) / sizeof(cases[0]); index++) {
            put32(GUEST_RETURN, cases[index].site);
            put32(GUEST_RETURN + cases[index].stack_offset, cases[index].caller);
            g_esp = GUEST_RETURN;
            sub_00372180();
        }
        bruteforce_perf_counters_take(&perf_counters);
        for (index = 0; index < sizeof(cases) / sizeof(cases[0]); index++)
            if (perf_counters.pfb[index].site != cases[index].site ||
                perf_counters.pfb[index].caller != cases[index].caller ||
                perf_counters.pfb[index].calls != 1)
                return 1;
        return 0;
    }
    if (strcmp(mode, "pfb-disabled") == 0 ||
        strcmp(mode, "pfb-enabled") == 0) {
        pfb_wait_enabled = strcmp(mode, "pfb-enabled") == 0;
        put32(MINIPORT, 0xFD000000u);
        g_esp = GUEST_RETURN;
        sub_00372180();
        return g_esp != GUEST_RETURN + 4 ||
               generated != !pfb_wait_enabled ||
               pfb_wait_calls != pfb_wait_enabled ||
               pfb_register != 0 ||
               (pfb_wait_enabled &&
                (g_eax != 0xFD000000u || g_ecx != 0x10000u));
    }
    if (strcmp(mode, "trap-disabled") == 0 || strcmp(mode, "trap-framework") == 0) {
        /* The framework's trap (RECOMP_PGRAPH_TRAP) leaves the handler alone:
         * its PGRAPH_INTR write acknowledges. */
        if (strcmp(mode, "trap-framework") == 0 &&
            _putenv_s("RECOMP_PGRAPH_TRAP", "1") != 0)
            return 2;
        g_esp = GUEST_RETURN;
        sub_00377F80();
        return generated != 1 || acknowledged || completed || g_esp != GUEST_RETURN + 12;
    }
    if (!strncmp(mode, "trap-", 5)) {
        if (_putenv_s("RECOMP_PGRAPH_IRQ", "1") != 0)
            return 2;
        put32(GUEST_RETURN + 4, MINIPORT);
        put32(GUEST_RETURN + 8, 5);
        g_esp = strcmp(mode, "trap-bad-stack") == 0 ? 0x01000000u : GUEST_RETURN;
        acknowledge_result = strcmp(mode, "trap-matched") == 0;
        sub_00377F80();
        if (strcmp(mode, "trap-bad-stack") == 0)
            return 2;
        return generated != 1 || acknowledged != 1 ||
               completed != acknowledge_result || g_esp != GUEST_RETURN + 12;
    }
    if (strcmp(mode, "disabled") == 0) {
        put32(DEVICE_GLOBAL, 0);
        sub_00371AB0_enter();
        return calls != 0;
    }
    if (_putenv_s("RECOMP_PB_EXEC", "1") != 0)
        return 2;

    if (!strncmp(mode, "event-", 6)) {
        /* event-trap: the framework's trap registers the event too, and
         * needs no staged walker. */
        int framework = strcmp(mode, "event-trap") == 0;
        if (_putenv_s(framework ? "RECOMP_PGRAPH_TRAP" : "RECOMP_PGRAPH_IRQ", "1") != 0 ||
            _putenv_s("RECOMP_PB_WALK",
                      framework || strcmp(mode, "event-wrong-walk") == 0 ? "" : "staged") != 0)
            return 2;
        connected_interrupt = strcmp(mode, "event-no-interrupt") == 0 ? 0 : INTERRUPT;
        put32(INTERRUPT + 4, strcmp(mode, "event-wrong-miniport") == 0
                              ? MINIPORT + 4 : MINIPORT);
        if (strcmp(mode, "event-concurrent") == 0) {
            for (i = 0; i < THREADS; ++i) {
                threads[i] = CreateThread(NULL, 0, register_many, NULL, 0, NULL);
                if (!threads[i]) return 2;
            }
            if (WaitForMultipleObjects(THREADS, threads, TRUE, 10000) != WAIT_OBJECT_0)
                return 2;
            for (i = 0; i < THREADS; ++i) CloseHandle(threads[i]);
            return event_calls != 1 || calls != THREADS * ITERATIONS;
        }
        sub_00371AB0_enter();
        if (strcmp(mode, "event-valid") == 0 || framework)
            return event_calls != 1;
        fprintf(stderr, "Expected event test mode to abort\n");
        return 2;
    }

    if (strcmp(mode, "valid") == 0) {
        sub_00371AB0_enter();
        put32(DEVICE_GLOBAL, DEVICE_B);
        sub_00371AB0_enter();
        return (uint32_t)target != SEMAPHORE_A || calls != 2;
    }
    if (strcmp(mode, "low-semaphore") == 0) {
        put32(DEVICE_A + 0x30u, LOW_SEMAPHORE);
        sub_00371AB0_enter();
        return (uint32_t)target != LOW_SEMAPHORE || calls != 1;
    }
    if (strcmp(mode, "concurrent") == 0) {
        for (i = 0; i < THREADS; ++i) {
            threads[i] = CreateThread(NULL, 0, register_many, NULL, 0, NULL);
            if (threads[i] == NULL)
                return 2;
        }
        if (WaitForMultipleObjects(THREADS, threads, TRUE, 10000) != WAIT_OBJECT_0)
            return 2;
        for (i = 0; i < THREADS; ++i)
            CloseHandle(threads[i]);
        return (uint32_t)target != SEMAPHORE_A || calls != THREADS * ITERATIONS;
    }
    if (strcmp(mode, "null-device") == 0)
        put32(DEVICE_GLOBAL, 0);
    else if (strcmp(mode, "unaligned-device") == 0)
        put32(DEVICE_GLOBAL, DEVICE_A + 1);
    else if (strcmp(mode, "overflow-device") == 0)
        put32(DEVICE_GLOBAL, 0xFFFFFFF0u);
    else if (strcmp(mode, "unmapped-device") == 0)
        put32(DEVICE_GLOBAL, 0x01000000u);
    else if (strcmp(mode, "null-semaphore") == 0)
        put32(DEVICE_A + 0x30u, 0);
    else if (strcmp(mode, "unaligned-semaphore") == 0)
        put32(DEVICE_A + 0x30u, SEMAPHORE_A + 2);
    else if (strcmp(mode, "outside-semaphore") == 0)
        put32(DEVICE_A + 0x30u, XBOX_CONTIG_BASE + XBOX_CONTIG_SIZE);
    else if (strcmp(mode, "unmapped-semaphore") == 0)
        put32(DEVICE_A + 0x30u, XBOX_CONTIG_BASE + 0x10000u);
    else if (strcmp(mode, "readonly-semaphore") == 0) {
        if (!VirtualProtect(guest + XBOX_CONTIG_BASE, 0x10000u, PAGE_READONLY, &old_protection))
            return 2;
    } else if (strcmp(mode, "changed-semaphore") == 0) {
        sub_00371AB0_enter();
        put32(DEVICE_A + 0x30u, SEMAPHORE_B);
    } else if (strcmp(mode, "icall") == 0) {
        put32(GUEST_RETURN, 0x00112233u);
        g_esp = GUEST_RETURN;
        g_eax = 0x55667788u;
        recomp_icall_fail_log(0x12345678u);
    } else if (strcmp(mode, "icall-bad-stack") == 0) {
        g_esp = 0x01000000u;
        recomp_icall_fail_log(0x12345678u);
    } else {
        fprintf(stderr, "Unknown test mode: %s\n", mode);
        return 2;
    }
    sub_00371AB0_enter();
    fprintf(stderr, "Expected the test mode to abort\n");
    return 2;
}
