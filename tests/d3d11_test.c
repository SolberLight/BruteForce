/*
 * CPU rasteriser versus Direct3D 11 back end (on WARP), same pushbuffer.
 *
 * Draws one synthetic scene through the executor either with the CPU
 * rasteriser ("cpu") or with the D3D11 back end on the WARP device ("gpu"),
 * then writes the presented surface's pixels to a file; test_d3d11.py
 * compares the two. The scene covers combiners (stage 0 times diffuse),
 * affine colour interpolation, a swizzled texture, depth testing, alpha
 * blending, render to texture without readback, and a texture rewritten at
 * the same address between frames. The "-vsh" modes draw the same scene
 * with a vertex program (oPos = v0, oD0 = v3, oT0 = v9) instead of the
 * fixed-function pipeline; "gpu-vsh" runs it on the GPU (draw_vsh) with
 * every batch verified against the interpreter.
 */
#define COBJMACROS
#include <windows.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kernel.h"
#include "nv2a_backend.h"
#include "nv2a_vsh_interp.h"
#include "xbox_memory_layout.h"
#include "gpu/d3d11_backend.h"
#include "gpu/d3d11_device_status.h"
#include "gpu/null_backend.h"
#include "gpu/render_scale_d3d11.h"
#include "gpu/texture_decode.h"
#include "gpu/upscale_diag_d3d11.h"
#include "perf_counters.h"
#include "video/gpu_present.h"

typedef void (*recomp_func_t)(void);
recomp_func_t recomp_lookup(uint32_t va) { (void)va; return NULL; }
recomp_func_t recomp_lookup_manual(uint32_t va) { (void)va; return NULL; }

extern void nv2a_pb_exec_method(uint32_t subch, uint32_t method, uint32_t param);
extern void nv2a_pb_exec_poll(void);
extern void nv2a_pb_exec_report(void);
extern int bruteforce_test_textures(int hardware);
extern int bruteforce_test_mipmaps(void);
extern int bruteforce_test_mip_p8_invalid(void);
extern int bruteforce_test_texture_lifetime(int strict);
extern int bruteforce_test_srv_pixel(ID3D11ShaderResourceView *srv, unsigned x,
                                    unsigned y, uint32_t *argb);
extern int bruteforce_test_shader_cache_keys(void);
extern int bruteforce_test_shader_cache_publication(int readonly, int different, int corrupt);
extern int bruteforce_test_shader_cache_temp_collision(int exhausted);

#define REQUIRE(condition, message) do { \
    if (!(condition)) { fprintf(stderr, "FAIL: %s\n", message); return 0; } \
} while (0)

#define B_SIZE 64u
#define A_SIZE 32u

static void method(uint32_t address, uint32_t value)
{
    nv2a_pb_exec_method(0, address, value);
}

static void method_float(uint32_t address, float value)
{
    uint32_t bits;
    memcpy(&bits, &value, sizeof bits);
    method(address, bits);
}

static void *guest(uint32_t va)
{
    return (void *)((uintptr_t)va + xbox_GetMemoryOffset());
}

static int initialize(const char *path)
{
    FILE *file = fopen(path, "rb");
    unsigned char *image;
    long length;
    int ok;

    REQUIRE(file != NULL, "open synthetic XBE");
    REQUIRE(fseek(file, 0, SEEK_END) == 0 && (length = ftell(file)) > 0 &&
            fseek(file, 0, SEEK_SET) == 0, "size synthetic XBE");
    image = (unsigned char *)malloc((size_t)length);
    REQUIRE(image != NULL, "allocate synthetic XBE");
    REQUIRE(fread(image, 1, (size_t)length, file) == (size_t)length &&
            fclose(file) == 0, "read synthetic XBE");
    ok = xbox_MemoryLayoutInit(image, (size_t)length);
    free(image);
    REQUIRE(ok, "initialize guest memory");
    return 1;
}

static HRESULT s_mock_removed_reason;
static HRESULT s_mock_query_result;

static HRESULT STDMETHODCALLTYPE mock_removed_reason(ID3D11Device *device)
{
    (void)device;
    return s_mock_removed_reason;
}

static HRESULT STDMETHODCALLTYPE mock_get_data(ID3D11DeviceContext *context,
                                                ID3D11Asynchronous *query, void *data,
                                                UINT size, UINT flags)
{
    (void)context; (void)query; (void)flags;
    if (s_mock_query_result == S_OK && data && size == sizeof(BOOL))
        *(BOOL *)data = TRUE;
    return s_mock_query_result;
}

static int test_device_status(const char *mode, const char *path)
{
    ID3D11DeviceVtbl vtable;
    ID3D11Device device;
    ID3D11DeviceContextVtbl context_vtable;
    ID3D11DeviceContext context;
    HRESULT result = S_OK;
    BOOL complete = FALSE;
    FILE *f = fopen(path, "wb");

    REQUIRE(f != NULL, "open mock device status output");
    memset(&vtable, 0, sizeof vtable);
    vtable.GetDeviceRemovedReason = mock_removed_reason;
    device.lpVtbl = &vtable;
    s_mock_removed_reason = S_OK;
    if (strstr(mode, "result-removed"))
        result = DXGI_ERROR_DEVICE_REMOVED;
    else if (strstr(mode, "result-reset"))
        result = DXGI_ERROR_DEVICE_RESET;
    else if (strstr(mode, "result-hung"))
        result = DXGI_ERROR_DEVICE_HUNG;
    else if (strstr(mode, "result-driver"))
        result = DXGI_ERROR_DRIVER_INTERNAL_ERROR;
    else if (strstr(mode, "unrelated"))
        result = E_OUTOFMEMORY;
    else if (strstr(mode, "reason-hung"))
        s_mock_removed_reason = DXGI_ERROR_DEVICE_HUNG;
    else if (strstr(mode, "reason-invalid"))
        s_mock_removed_reason = DXGI_ERROR_INVALID_CALL;
    else if (strcmp(mode, "device-pending") == 0) {
        result = S_FALSE;
        s_mock_removed_reason = DXGI_ERROR_DEVICE_REMOVED;
    }
    REQUIRE(fwrite("pending", 1, 7, f) == 7 && fflush(f) == 0, "write pending marker");
    if (strstr(mode, "device-poll")) {
        memset(&context_vtable, 0, sizeof context_vtable);
        context_vtable.GetData = mock_get_data;
        context.lpVtbl = &context_vtable;
        s_mock_query_result = S_OK;
        if (strstr(mode, "poll-pending") || strstr(mode, "poll-lost"))
            s_mock_query_result = S_FALSE;
        if (strstr(mode, "poll-lost"))
            s_mock_removed_reason = DXGI_ERROR_DEVICE_REMOVED;
        if (strstr(mode, "poll-result-removed"))
            s_mock_query_result = DXGI_ERROR_DEVICE_REMOVED;
        result = gpu_d3d11_get_data(&device, &context, NULL, &complete, sizeof complete, 0,
                                    "synthetic visibility poll");
        if (result == S_FALSE) {
            REQUIRE(fclose(f) == 0, "close pending marker");
            return 1;
        }
        REQUIRE(result == S_OK && complete, "mock query completed");
    } else {
        gpu_d3d11_check_device(&device, result, "synthetic pending GPU work");
    }
    REQUIRE(fwrite(" completed", 1, 10, f) == 10 && fclose(f) == 0,
            "write completed marker");
    return 1;
}

static void surface(uint32_t va, uint32_t size, uint32_t zeta)
{
    method(0x0200, size << 16);
    method(0x0204, size << 16);
    method(0x0208, 0x128);                           /* linear A8R8G8B8, Z24S8 */
    method(0x020C, (size * 4) | (size * 4) << 16);
    method(0x0210, va - XBOX_CONTIG_BASE);
    method(0x0214, zeta ? zeta - XBOX_CONTIG_BASE : 0);
}

static void clear(uint32_t flags, uint32_t color, uint32_t zstencil)
{
    method(0x1D8C, zstencil);
    method(0x1D90, color);
    method(0x1D94, flags);
}

/* Stage 0 times diffuse in one general combiner stage (or diffuse alone
 * when stage 0 is off), written to spare0, no final combiner. */
static void combiners(int textured)
{
    method(0x1E70, textured ? 1u : 0u);              /* stage program */
    method(0x0AC0, (textured ? 0x08u : 0x20u) << 24 | 0x04u << 16);   /* colour ICW */
    method(0x0260, (textured ? 0x18u : 0x30u) << 24 | 0x14u << 16);   /* alpha ICW */
    method(0x1E40, 0x0Cu << 4);                      /* colour OCW: AB -> spare0 */
    method(0x0AA0, 0x0Cu << 4);                      /* alpha OCW */
    method(0x0288, 0);
    method(0x028C, 0);
    method(0x1E60, 1);                               /* one stage */
}

typedef struct { float x, y, z, w; } Pos;

/* A fixed-function batch: positions, D3DCOLOR diffuse and stage-0
 * coordinates in three guest arrays, drawn as DRAW_ARRAYS. */
static void draw_with_texcoords(uint32_t prim, const Pos *p, const uint32_t *c,
                                const float *uv, unsigned components, unsigned n, uint32_t vb)
{
    Pos *pp = (Pos *)guest(vb);
    uint32_t *cc = (uint32_t *)guest(vb + 0x400);
    float *tt = (float *)guest(vb + 0x800);
    unsigned i, j;

    for (i = 0; i < n; ++i) {
        pp[i] = p[i];
        cc[i] = c[i];
        for (j = 0; j < components; ++j)
            tt[i * components + j] = uv[i * components + j];
    }
    method(0x1720, vb - XBOX_CONTIG_BASE);
    method(0x1760, 0x1042);                          /* float4, stride 16 */
    method(0x172C, vb + 0x400 - XBOX_CONTIG_BASE);
    method(0x176C, 0x0440);                          /* D3DCOLOR, stride 4 */
    method(0x1744, vb + 0x800 - XBOX_CONTIG_BASE);
    method(0x1784, (components * 4) << 8 | components << 4 | 2);
    method(0x17FC, prim);
    method(0x1810, (n - 1) << 24);
    method(0x17FC, 0);
}

static void draw(uint32_t prim, const Pos *p, const uint32_t *c, const float (*uv)[2],
                 unsigned n, uint32_t vb)
{
    draw_with_texcoords(prim, p, c, &uv[0][0], 2, n, vb);
}

static void texture_swizzled8(uint32_t va)
{
    method(0x1B00, va - XBOX_CONTIG_BASE);
    method(0x1B04, 2u << 4 | 0x06u << 8 | 1u << 16 | 3u << 20 | 3u << 24);
    method(0x1B08, 1u | 1u << 8);                    /* wrap */
    method(0x1B14, 1u << 24 | 1u << 16);             /* nearest */
}

static void texture_linear_stage(unsigned stage, uint32_t va, unsigned width,
                                 unsigned height, unsigned pitch, unsigned format)
{
    uint32_t base = 0x1B00 + stage * 0x40;
    method(base, va - XBOX_CONTIG_BASE);
    method(base + 0x04, 2u << 4 | format << 8 | 1u << 16);
    method(base + 0x10, pitch << 16);
    method(base + 0x1C, width << 16 | height);
    method(base + 0x08, 3u | 3u << 8);              /* clamp */
    method(base + 0x14, 1u << 24 | 1u << 16);
}

static void texture_linear(uint32_t va, uint32_t size)
{
    texture_linear_stage(0, va, size, size, size * 4, 0x12);
}

static void texture_palette8(uint32_t va, uint32_t palette)
{
    method(0x1B00, va - XBOX_CONTIG_BASE);
    method(0x1B04, 2u << 4 | 0x0Bu << 8 | 1u << 16 | 3u << 20 | 3u << 24);
    method(0x1B20, palette - XBOX_CONTIG_BASE);
    method(0x1B08, 1u | 1u << 8);
    method(0x1B14, 1u << 24 | 1u << 16);
}

static void texture_palette_stage(unsigned stage, uint32_t va, uint32_t palette,
                                  unsigned length_code)
{
    uint32_t base = 0x1B00 + stage * 0x40;
    method(base, va - XBOX_CONTIG_BASE);
    method(base + 0x04, 2u << 4 | 0x0Bu << 8 | 1u << 16 | 3u << 20 | 3u << 24);
    method(base + 0x20, (palette - XBOX_CONTIG_BASE) | length_code << 2);
    method(base + 0x08, 1u | 1u << 8);
    method(base + 0x14, 1u << 24 | 1u << 16);
}

static void combiners_stage(unsigned stage)
{
    method(0x1E70, 1u << (stage * 5));
    method(0x0AC0, (0x08u + stage) << 24 | 0x04u << 16);
    method(0x0260, (0x18u + stage) << 24 | 0x14u << 16);
    method(0x1E40, 0x0Cu << 4);
    method(0x0AA0, 0x0Cu << 4);
    method(0x0288, 0);
    method(0x028C, 0);
    method(0x1E60, 1);
}

static void report_at(uint32_t report, unsigned index)
{
    ((volatile uint32_t *)guest(report + index * 16))[3] = 0xFFFFFFFFu;
    method(0x17D0, report + index * 16 - XBOX_CONTIG_BASE);
}

static void flip(void)
{
    method(0x012C, 0);
    method(0x0130, 0);
}

/* mov oD0, v3; mov oT0, v9; mov oPos, v0 (FINAL). */
static void load_program(void)
{
    const uint32_t color_ins[4] = {
        0, (1u << 21) | 0x1Bu | (3u << 9), 2u << 26, (0xFu << 12) | (1u << 11) | (3u << 3)
    };
    const uint32_t tex_ins[4] = {
        0, (1u << 21) | 0x1Bu | (9u << 9), 2u << 26, (0xFu << 12) | (1u << 11) | (9u << 3)
    };
    const uint32_t position_ins[4] = {
        0, (1u << 21) | 0x1Bu, 2u << 26, (0xFu << 12) | (1u << 11) | 1u
    };
    nv2a_vsh_set_instruction(0, color_ins);
    nv2a_vsh_set_instruction(1, tex_ins);
    nv2a_vsh_set_instruction(2, position_ins);
    method(0x1E94, 2);                               /* TRANSFORM_EXECUTION_MODE: program */
}

static void screen_quad(uint32_t color)
{
    static const float points[4][2] = {{0, 0}, {64, 0}, {64, 64}, {0, 64}};
    unsigned i;
    method(0x17FC, 8);
    method(0x194C, color);
    for (i = 0; i < 4; ++i) {
        method_float(0x1500, points[i][0]);
        method_float(0x1504, points[i][1]);
        method_float(0x1508, 1);
    }
    method(0x17FC, 0);
}

static void identity_matrix(void)
{
    unsigned i;
    for (i = 0; i < 16; ++i)
        method_float(0x0680 + i * 4, i % 5 == 0 ? 1.0f : 0.0f);
    method(0x0314, 0);
}

static int save_frame(FILE *f, uint32_t color)
{
    flip();
    return fwrite(guest(color), 4, B_SIZE * B_SIZE, f) == B_SIZE * B_SIZE;
}

typedef struct PackedVshVertex {
    int16_t position[4];
    uint8_t diffuse[4];
    uint32_t normal;
} PackedVshVertex;

static int scene_vsh_packed(const char *out_path, int short3, int ubyte4)
{
    static const int16_t positions[3][4] = {
        {-4, 4, 1, 1}, {24, 4, 1, 1}, {-4, 28, 1, 1}
    };
    static const int normal[3][3] = {
        {-1023, 511, -511}, {1023, -1023, 511}, {-1, 1, 0}
    };
    uint32_t b = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t vb = xbox_ContiguousAlloc(0x1000, 4096);
    PackedVshVertex *vertices;
    FILE *f;
    unsigned i;

    REQUIRE(sizeof(PackedVshVertex) == 16 && b && vb, "allocate packed VSH fixture");
    vertices = (PackedVshVertex *)guest(vb);
    for (i = 0; i < 3; ++i) {
        memcpy(vertices[i].position, positions[i], sizeof positions[i]);
        if (short3)
            vertices[i].position[3] = -123;
        vertices[i].diffuse[0] = 32;
        vertices[i].diffuse[1] = 128;
        vertices[i].diffuse[2] = 224;
        vertices[i].diffuse[3] = ubyte4 ? 255 : 0x5D;
        vertices[i].normal = ((uint32_t)normal[i][0] & 0x7FFu) |
                             (((uint32_t)normal[i][1] & 0x7FFu) << 11) |
                             (((uint32_t)normal[i][2] & 0x3FFu) << 22);
    }
    identity_matrix();
    load_program();
    surface(b, B_SIZE, 0);
    combiners(0);
    method(0x030C, 0);
    method(0x0358, 0x01010101);
    clear(0xF0, 0xFF000000u, 0);
    method(0x1720, vb - XBOX_CONTIG_BASE);
    method(0x1760, short3 ? 0x1035 : 0x1045);
    method(0x172C, vb + 8 - XBOX_CONTIG_BASE);
    method(0x176C, ubyte4 ? 0x1044 : 0x1034);
    method(0x1744, vb + 12 - XBOX_CONTIG_BASE);
    method(0x1784, 0x1016);
    method(0x17FC, 5);
    method(0x1810, 2u << 24);
    method(0x17FC, 0);
    f = fopen(out_path, "wb");
    REQUIRE(f != NULL, "open packed VSH output");
    REQUIRE(save_frame(f, b) && fclose(f) == 0, "write packed VSH output");
    nv2a_pb_exec_report();
    puts("packed VSH fixture drawn");
    return 1;
}

static void load_relative_program(void)
{
    const uint32_t arl[4] = {
        0, (13u << 21) | 0x1Bu | (9u << 9), 2u << 26, 0
    };
    const uint32_t color[4] = {
        0, (1u << 21) | (3u << 13) | 0x1Bu, 3u << 26,
        (0xFu << 12) | (1u << 11) | (3u << 3) | (1u << 1)
    };
    const uint32_t position[4] = {
        0, (1u << 21) | 0x1Bu, 2u << 26, (0xFu << 12) | (1u << 11) | 1u
    };
    nv2a_vsh_set_instruction(0, arl);
    nv2a_vsh_set_instruction(1, color);
    nv2a_vsh_set_instruction(2, position);
    method(0x1E94, 2);
}

static int scene_vsh_relative(const char *out_path)
{
    static const float offsets[8] = {-1.75f, -1.0f, 0.0f, 1.25f,
                                     2.0f, 188.0f, 189.0f, -4.0f};
    static const float constants[6][4] = {
        {1, 1, 1, 1}, {1, 0, 1, 1}, {1, 0, 0, 1},
        {0, 1, 0, 1}, {0, 0, 1, 1}, {1, 1, 0, 1}
    };
    static const float cyan[4] = {0, 1, 1, 1};
    static const uint32_t white[4] = {
        0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu
    };
    uint32_t b = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t vb = xbox_ContiguousAlloc(0x1000, 4096);
    FILE *f;
    unsigned i;

    REQUIRE(b && vb, "allocate relative VSH fixture");
    identity_matrix();
    load_relative_program();
    for (i = 0; i < 6; ++i)
        nv2a_vsh_set_constant(i, constants[i]);
    nv2a_vsh_set_constant(191, cyan);
    surface(b, B_SIZE, 0);
    combiners(0);
    method(0x030C, 0);
    method(0x0358, 0x01010101);
    clear(0xF0, 0xFF000000u, 0);
    for (i = 0; i < 8; ++i) {
        float x = 2.0f + (float)(i % 4) * 16.0f;
        float y = 2.0f + (float)(i / 4) * 20.0f;
        Pos p[4] = {{x, y, 1, 1}, {x + 12, y, 1, 1},
                    {x + 12, y + 12, 1, 1}, {x, y + 12, 1, 1}};
        float uv[4][2] = {{offsets[i], 0}, {offsets[i], 0},
                          {offsets[i], 0}, {offsets[i], 0}};
        draw(8, p, white, uv, 4, vb);
    }
    f = fopen(out_path, "wb");
    REQUIRE(f != NULL, "open relative VSH output");
    REQUIRE(save_frame(f, b) && fclose(f) == 0, "write relative VSH output");
    nv2a_pb_exec_report();
    puts("relative VSH fixture drawn");
    return 1;
}

static int scene_vsh_culling(const char *out_path)
{
    static const struct { uint32_t enable, face, front; } cases[] = {
        {0, 0x405, 0x900}, {1, 0x405, 0x900}, {1, 0x405, 0x901},
        {1, 0x404, 0x900}, {1, 0x408, 0x900}, {2, 0x405, 0x900},
        {3, 0x405, 0x900}
    };
    static const Pos clockwise[3] = {{4, 4, 1, 1}, {24, 4, 1, 1}, {4, 24, 1, 1}};
    static const Pos counter[3] = {{36, 4, 1, 1}, {36, 24, 1, 1}, {56, 4, 1, 1}};
    static const Pos strip[4] = {{4, 36, 1, 1}, {24, 36, 1, 1},
                                  {4, 56, 1, 1}, {24, 56, 1, 1}};
    static const uint32_t red[4] = {0xFFFF0000u, 0xFFFF0000u, 0xFFFF0000u, 0xFFFF0000u};
    static const uint32_t green[4] = {0xFF00FF00u, 0xFF00FF00u, 0xFF00FF00u, 0xFF00FF00u};
    static const uint32_t blue[4] = {0xFF0000FFu, 0xFF0000FFu, 0xFF0000FFu, 0xFF0000FFu};
    static const float uv[4][2] = {{0, 0}, {0, 0}, {0, 0}, {0, 0}};
    uint32_t b = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t vb = xbox_ContiguousAlloc(0x1000, 4096);
    FILE *f;
    unsigned i;

    REQUIRE(b && vb, "allocate VSH culling fixture");
    f = fopen(out_path, "wb");
    REQUIRE(f != NULL, "open VSH culling output");
    identity_matrix();
    load_program();
    surface(b, B_SIZE, 0);
    combiners(0);
    method(0x030C, 0);
    method(0x0358, 0x01010101);
    for (i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        method(0x039C, cases[i].face);
        method(0x03A0, cases[i].front);
        method(0x0308, cases[i].enable);
        clear(0xF0, 0xFF000000u, 0);
        draw(6, strip, blue, uv, 4, vb);
        draw(5, clockwise, red, uv, 3, vb);
        draw(5, counter, green, uv, 3, vb);
        REQUIRE(save_frame(f, b), "save VSH culling frame");
    }
    REQUIRE(fclose(f) == 0, "close VSH culling output");
    nv2a_pb_exec_report();
    puts("VSH culling fixture drawn");
    return 1;
}

static void sample_quad(float x, float y, float u, float v, uint32_t vb)
{
    const Pos p[4] = {{x, y, 0, 1}, {x + 10, y, 0, 1},
                      {x + 10, y + 10, 0, 1}, {x, y + 10, 0, 1}};
    static const uint32_t white[4] = {
        0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu
    };
    const float uv[4][2] = {{u, v}, {u, v}, {u, v}, {u, v}};
    draw(8, p, white, uv, 4, vb);
}

static int scene_unsupported_cache(const char *out_path)
{
    uint32_t b = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t tex = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t vb = xbox_ContiguousAlloc(0x1000, 4096);
    uint32_t *pixels;
    DWORD old_protect, ignored;
    unsigned i;
    FILE *f;

    REQUIRE(b && tex && vb, "allocate unsupported texture fixture");
    pixels = (uint32_t *)guest(tex);
    for (i = 0; i < B_SIZE * B_SIZE; ++i)
        pixels[i] = 0xFF00FF00u;
    identity_matrix();
    surface(b, B_SIZE, 0);
    clear(0xF0, 0xFF000000u, 0);
    texture_linear_stage(0, tex, B_SIZE, B_SIZE, B_SIZE * 4, 0x2E);
    combiners(1);
    for (i = 0; i < 3; ++i)
        sample_quad(2, 2, 0.03f, 0.03f, vb);

    REQUIRE(VirtualProtect(guest(tex), B_SIZE * B_SIZE * 4, PAGE_NOACCESS, &old_protect),
            "protect unsupported texture");
    sample_quad(16, 2, 0.03f, 0.03f, vb);
    REQUIRE(VirtualProtect(guest(tex), B_SIZE * B_SIZE * 4, old_protect, &ignored),
            "restore unsupported texture");

    texture_linear(tex, B_SIZE);
    sample_quad(30, 2, 0.03f, 0.03f, vb);
    surface(tex, B_SIZE, 0);
    clear(0xF0, 0xFF0000FFu, 0);
    surface(b, B_SIZE, 0);
    texture_linear_stage(0, tex, B_SIZE, B_SIZE, B_SIZE * 4, 0x2E);
    sample_quad(44, 2, 0.03f, 0.03f, vb);
    flip();
    f = fopen(out_path, "wb");
    REQUIRE(f != NULL, "open unsupported texture output");
    REQUIRE(fwrite(guest(b), 4, B_SIZE * B_SIZE, f) == B_SIZE * B_SIZE &&
            fclose(f) == 0, "write unsupported texture output");
    puts("unsupported texture cache fixture drawn");
    return 1;
}

static int scene_failed_upload_cache(const char *out_path)
{
    uint32_t b = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t good = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t bad = xbox_ContiguousAlloc(0x4000, 4096);
    uint32_t vb = xbox_ContiguousAlloc(0x1000, 4096);
    unsigned i;
    FILE *f;

    REQUIRE(b && good && bad && vb, "allocate failed upload fixture");
    for (i = 0; i < B_SIZE * B_SIZE; ++i)
        ((uint32_t *)guest(good))[i] = 0xFF00FF00u;
    memset(guest(bad), 0, 0x4000);
    identity_matrix();
    surface(b, B_SIZE, 0);
    clear(0xF0, 0xFF000000u, 0);
    texture_linear(good, B_SIZE);
    combiners(1);
    sample_quad(2, 2, 0.03f, 0.03f, vb);

    for (i = 0; i < 4; ++i) {
        texture_linear_stage(0, bad + (i / 2) * 4, 16, 8, 64, 0x12);
        method(0x1B04, 2u << 4 | 0x12u << 8 | 1u << 16 | 1u << 2);
        method(0x1E70, 3);
        sample_quad(2, 16, 0.03f, 0.03f, vb);
    }

    texture_linear(good, B_SIZE);
    combiners(1);
    sample_quad(16, 2, 0.03f, 0.03f, vb);
    flip();
    f = fopen(out_path, "wb");
    REQUIRE(f != NULL, "open failed upload output");
    REQUIRE(fwrite(guest(b), 4, B_SIZE * B_SIZE, f) == B_SIZE * B_SIZE &&
            fclose(f) == 0, "write failed upload output");
    puts("failed upload cache fixture drawn");
    return 1;
}

static int scene_cache_rewrite(const char *out_path)
{
    uint32_t b = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t tex = xbox_ContiguousAlloc(64 * 64 * 4, 4096);
    uint32_t vb = xbox_ContiguousAlloc(0x1000, 4096);
    uint32_t *pixels;
    unsigned i, generation = 1;
    FILE *f;

    REQUIRE(b && tex && vb, "allocate texture-cache fixture");
    pixels = (uint32_t *)guest(tex);
    for (i = 0; i < 64 * 64; ++i)
        pixels[i] = 0xFFFF0000u;
    identity_matrix();
    surface(b, B_SIZE, 0);
    clear(0xF0, 0xFF000000u, 0);
    texture_linear(tex, 64);
    combiners(1);
    sample_quad(2, 2, 2.03f, 0.03f, vb);
    for (i = 0; i < 64 * 64; ++i)
        pixels[i] = 0xFF00FF00u;
    sample_quad(16, 2, 2.03f, 0.03f, vb);
    flip();
    generation++;

    /* Stabilise this entry and then alter a pixel outside all 128 sparse
     * eight-byte samples in the old cache. Avoid its periodic full check. */
    for (i = 0; i < 36; ++i) {
        sample_quad(2, 18, 2.03f, 0.03f, vb);
        flip();
        generation++;
    }
    if (((generation + (tex >> 12)) & 31u) == 0) {
        sample_quad(2, 18, 2.03f, 0.03f, vb);
        flip();
    }
    pixels[2] = 0xFF0000FFu;             /* bytes 8..11 are not sampled */
    sample_quad(16, 18, 2.03f, 0.03f, vb);
    flip();
    f = fopen(out_path, "wb");
    REQUIRE(f != NULL, "open texture-cache output");
    REQUIRE(fwrite(guest(b), 4, B_SIZE * B_SIZE, f) == B_SIZE * B_SIZE &&
            fclose(f) == 0, "write texture-cache output");
    puts("texture-cache rewrites drawn");
    return 1;
}

static int scene_short_palettes(const char *out_path, int invalid_index,
                                int short_allocation, unsigned stage)
{
    static const uint32_t colors[4] = {0xFFFF0000u, 0xFF00FF00u, 0xFF0000FFu,
                                       0xFFFFFF00u};
    uint32_t b = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t vb = xbox_ContiguousAlloc(0x1000, 4096);
    unsigned code;
    FILE *f;

    REQUIRE(b && vb, "allocate P8 fixture surface");
    identity_matrix();
    surface(b, B_SIZE, 0);
    clear(0xF0, 0xFF000000u, 0);
    for (code = 0; code < 4; ++code) {
        unsigned entries = 256u >> code;
        uint32_t tex = xbox_ContiguousAlloc(0x1000, 4096);
        uint32_t allocation = xbox_ContiguousAlloc(short_allocation ? 0x1000 : 0x2000, 4096);
        uint32_t palette;
        DWORD old_protect;
        uint32_t *table;

        REQUIRE(tex && allocation, "allocate P8 fixture texture and palette");
        if (short_allocation || invalid_index) {
            entries = 32;
            code = 3;
        }
        palette = allocation + 0x1000 - (short_allocation ? 64 : entries * 4);
        memset(guest(tex), invalid_index ? entries : entries - 1, 64);
        table = (uint32_t *)guest(palette);
        if (short_allocation)
            table[0] = 0xFFFF0000u;
        else {
            memset(table, 0, entries * 4);
            table[entries - 1] = colors[code];
            REQUIRE(VirtualProtect(guest(allocation + 0x1000), 0x1000,
                                   PAGE_NOACCESS, &old_protect), "guard P8 palette end");
        }
        texture_palette_stage(stage, tex, palette, code);
        combiners_stage(stage);
        sample_quad((float)(2 + code * 14), 2, 0.03f, 0.03f, vb);
        if (short_allocation || invalid_index)
            break;
    }
    flip();
    f = fopen(out_path, "wb");
    REQUIRE(f != NULL, "open P8 output");
    REQUIRE(fwrite(guest(b), 4, B_SIZE * B_SIZE, f) == B_SIZE * B_SIZE &&
            fclose(f) == 0, "write P8 output");
    puts("short palettes drawn");
    return 1;
}

static int scene_p8_rewrite(const char *out_path, int invalid_index, int shrink,
                            unsigned stage)
{
    uint32_t b = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t vb = xbox_ContiguousAlloc(0x1000, 4096);
    uint32_t tex = xbox_ContiguousAlloc(0x1000, 4096);
    uint32_t palette = xbox_ContiguousAlloc(0x1000, 4096);
    uint32_t *table;
    FILE *f;

    REQUIRE(b && vb && tex && palette, "allocate P8 rewrite fixture");
    memset(guest(tex), shrink ? 32 : 0, 64);
    table = (uint32_t *)guest(palette);
    memset(table, 0, 256 * 4);
    table[0] = 0xFFFF0000u;
    table[1] = 0xFF00FF00u;
    table[32] = 0xFF0000FFu;
    identity_matrix();
    surface(b, B_SIZE, 0);
    clear(0xF0, 0xFF000000u, 0);
    texture_palette_stage(stage, tex, palette, shrink ? 0u : 3u);
    combiners_stage(stage);
    sample_quad(2, 2, 0.03f, 0.03f, vb);
    if (shrink)
        method(0x1B20 + stage * 0x40, (palette - XBOX_CONTIG_BASE) | 3u << 2);
    else
        memset(guest(tex), invalid_index ? 32 : 1, 64);
    sample_quad(16, 2, 0.03f, 0.03f, vb);
    if (!invalid_index && !shrink) {
        table[1] = 0xFF0000FFu;
        sample_quad(30, 2, 0.03f, 0.03f, vb);
    }
    flip();
    f = fopen(out_path, "wb");
    REQUIRE(f != NULL, "open P8 rewrite output");
    REQUIRE(fwrite(guest(b), 4, B_SIZE * B_SIZE, f) == B_SIZE * B_SIZE &&
            fclose(f) == 0, "write P8 rewrite output");
    puts("P8 rewrites drawn");
    return 1;
}

static int scene_perf_counters(const char *out_path)
{
    uint32_t b = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t vb = xbox_ContiguousAlloc(0x1000, 4096);
    uint32_t tex = xbox_ContiguousAlloc(0x1000, 4096);
    uint32_t palette = xbox_ContiguousAlloc(0x1000, 4096);
    uint32_t *table;
    BruteForcePerfCounters counters, reset_counters;
    FILE *f;

    REQUIRE(b && vb && tex && palette, "allocate performance-counter fixture");
    memset(guest(tex), 0, 64);
    table = (uint32_t *)guest(palette);
    memset(table, 0, 256 * 4);
    table[0] = 0xFFFF0000u;
    table[1] = 0xFF00FF00u;
    identity_matrix();
    surface(b, B_SIZE, 0);
    clear(0xF0, 0xFF000000u, 0);
    texture_palette_stage(0, tex, palette, 3);
    combiners_stage(0);
    sample_quad(2, 2, 0.03f, 0.03f, vb);
    sample_quad(16, 2, 0.03f, 0.03f, vb);
    memset(guest(tex), 1, 64);
    sample_quad(30, 2, 0.03f, 0.03f, vb);
    table[1] = 0xFF0000FFu;
    sample_quad(44, 2, 0.03f, 0.03f, vb);
    flip();

    bruteforce_perf_counters_take(&counters);
    bruteforce_perf_counters_take(&reset_counters);
    REQUIRE(counters.guest_range.calls >= 8 &&
            counters.guest_range.accepted == counters.guest_range.calls &&
            counters.guest_range.rejected == 0 &&
            counters.guest_range.virtual_queries == 0 &&
            counters.guest_range.query_failures == 0,
            "checked guest-range counters");
    REQUIRE(counters.texture.lookups >= 4 &&
            counters.texture.probes >= 3 &&
            counters.texture.key_hits >= 3 &&
            counters.texture.key_misses >= 1,
            "texture key lookup counters");
    REQUIRE(counters.texture.exact_checks >= 3 &&
            counters.texture.exact_hits >= 1 &&
            counters.texture.source_compare_bytes > 0 &&
            counters.texture.palette_compare_bytes > 0,
            "exact texture comparison counters");
    REQUIRE(counters.texture.snapshot_copies >= 3 &&
            counters.texture.snapshot_copy_bytes > 0 &&
            counters.texture.rewrites >= 2,
            "texture snapshot and rewrite counters");
    REQUIRE(counters.pixel_shader_compile.calls >= 1 &&
            counters.pixel_shader_compile.failures == 0 &&
            counters.pixel_shader_compile.ticks > 0,
            "uncached pixel-shader compile timing counters");
    REQUIRE(reset_counters.guest_range.calls == 0 &&
            reset_counters.texture.lookups == 0 &&
            reset_counters.texture.exact_checks == 0 &&
            reset_counters.pixel_shader_compile.calls == 0,
            "performance counter snapshot resets the interval");

    f = fopen(out_path, "wb");
    REQUIRE(f != NULL, "open performance-counter output");
    REQUIRE(fwrite(guest(b), 4, B_SIZE * B_SIZE, f) == B_SIZE * B_SIZE &&
            fclose(f) == 0, "write performance-counter output");
    printf("D3D11 performance counters validated: %llu range checks,"
           " %llu texture lookups, %llu exact checks\n",
           (unsigned long long)counters.guest_range.calls,
           (unsigned long long)counters.texture.lookups,
           (unsigned long long)counters.texture.exact_checks);
    return 1;
}

static int scene_p8_reprotect(int protect_palette, unsigned stage)
{
    uint32_t b = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t vb = xbox_ContiguousAlloc(0x1000, 4096);
    uint32_t tex = xbox_ContiguousAlloc(0x1000, 4096);
    uint32_t palette = xbox_ContiguousAlloc(0x1000, 4096);
    DWORD old_protect;

    REQUIRE(b && vb && tex && palette, "allocate P8 reprotection fixture");
    memset(guest(tex), 0, 64);
    ((uint32_t *)guest(palette))[0] = 0xFFFF0000u;
    identity_matrix();
    surface(b, B_SIZE, 0);
    clear(0xF0, 0xFF000000u, 0);
    texture_palette_stage(stage, tex, palette, 3);
    combiners_stage(stage);
    sample_quad(2, 2, 0.03f, 0.03f, vb);
    REQUIRE(VirtualProtect(guest(protect_palette ? palette : tex), 0x1000,
                           PAGE_NOACCESS, &old_protect), "protect cached P8 range");
    sample_quad(16, 2, 0.03f, 0.03f, vb);
    return 0;
}

static int scene_p8_bad_range(const char *mode)
{
    uint32_t b = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t vb = xbox_ContiguousAlloc(0x1000, 4096);
    int bad_texture = strstr(mode, "texture") != NULL;
    int short_texture = strstr(mode, "short-texture") != NULL;
    uint32_t tex_alloc = xbox_ContiguousAlloc(short_texture ? 0x1000 : 0x2000, 4096);
    uint32_t pal_alloc = xbox_ContiguousAlloc(0x2000, 4096);
    uint32_t tex, palette;
    DWORD old_protect;

    REQUIRE(b && vb && tex_alloc && pal_alloc, "allocate invalid P8 range fixture");
    tex = bad_texture ? tex_alloc + 0x1000 - 128 : tex_alloc;
    palette = bad_texture ? pal_alloc : pal_alloc + 0x1000 - 64;
    memset(guest(tex), 0, bad_texture ? 128 : 64);
    *(uint32_t *)guest(palette) = 0xFFFF0000u;
    if (!short_texture) {
        uint32_t guard = bad_texture ? tex_alloc + 0x1000 : pal_alloc + 0x1000;
        REQUIRE(VirtualProtect(guest(guard), 0x1000, PAGE_NOACCESS, &old_protect),
                "guard invalid P8 range");
    }
    identity_matrix();
    surface(b, B_SIZE, 0);
    clear(0xF0, 0xFF000000u, 0);
    texture_palette_stage(0, tex, palette, 3);
    if (bad_texture)
        method(0x1B04, 2u << 4 | 0x0Bu << 8 | 1u << 16 | 4u << 20 | 4u << 24);
    combiners_stage(0);
    sample_quad(2, 2, 0.03f, 0.03f, vb);
    return 0;
}

static uint32_t bounds(unsigned first, unsigned last)
{
    return first | last << 16;
}

static void clear_rect(unsigned x0, unsigned y0, unsigned x1, unsigned y1)
{
    method(0x1D98, bounds(x0, x1));
    method(0x1D9C, bounds(y0, y1));
}

static int scene_clear_rect(const char *out_path, int program, int vertical_first)
{
    static const Pos near_quad[4] = {{0, 0, 1000, 1}, {64, 0, 1000, 1},
                                     {64, 64, 1000, 1}, {0, 64, 1000, 1}};
    static const Pos mid_quad[4] = {{0, 0, 8388608.0f, 1}, {64, 0, 8388608.0f, 1},
                                    {64, 64, 8388608.0f, 1}, {0, 64, 8388608.0f, 1}};
    static const Pos z16_quad[4] = {{0, 0, 32768, 1}, {64, 0, 32768, 1},
                                    {64, 64, 32768, 1}, {0, 64, 32768, 1}};
    static const uint32_t green[4] = {0xFF00FF00u, 0xFF00FF00u, 0xFF00FF00u, 0xFF00FF00u};
    static const float uv[4][2] = {{0, 0}, {0, 0}, {0, 0}, {0, 0}};
    uint32_t b = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t z = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t vb = xbox_ContiguousAlloc(0x1000, 4096);
    FILE *f = fopen(out_path, "wb");

    REQUIRE(b && z && vb && f, "initialize rectangular clear fixture");
    identity_matrix();
    if (program)
        load_program();
    surface(b, B_SIZE, z);
    combiners(0);

    method(vertical_first ? 0x1D9C : 0x1D98, bounds(10, 19));
    clear(0xF3, 0xAA112233u, 0xFFFFFF00u);
    REQUIRE(save_frame(f, b), "save incomplete-clear-rectangle frame");

    clear_rect(0, 0, 63, 63);
    clear(0xF3, 0xFF2674A1u, 0xFFFFFF00u);
    clear_rect(0, 0, 63, 7);
    clear(0xF3, 0xFF000000u, 0);
    clear_rect(0, 56, 63, 63);
    clear(0xF3, 0xFF000000u, 0);
    method(0x030C, 1);
    method(0x0354, 0x201);
    method(0x035C, 0);
    draw(8, near_quad, green, uv, 4, vb);
    REQUIRE(save_frame(f, b), "save depth-tested letterbox frame");

    clear_rect(0, 0, 63, 63);
    clear(0xF3, 0x7F102030u, 0xFFFFFF00u);
    clear_rect(10, 20, 19, 29);
    clear(0x10, 0xFFCCBBAAu, 0);
    clear(0x40, 0xFFFFEE77u, 0);
    clear(0x80, 0x66123456u, 0);
    clear_rect(20, 20, 29, 29);
    clear(0x20, 0xFF004400u, 0);
    REQUIRE(save_frame(f, b), "save per-channel clear frame");

    clear_rect(0, 0, 63, 63);
    clear(0x10, 0xFF551122u, 0);
    REQUIRE(save_frame(f, b), "save full-surface masked clear frame");

    clear(0xF3, 0xFF101010u, 0xFFFFFF7Bu);
    clear_rect(60, 60, 80, 80);
    clear(0xF0, 0xFFF0A000u, 0);
    clear_rect(20, 0, 18, 63);
    clear(0xF3, 0, 0);
    clear_rect(0, 30, 63, 28);
    clear(0xF3, 0, 0);
    clear_rect(65535, 0, 65535, 63);
    clear(0xF3, 0, 0);
    REQUIRE(save_frame(f, b), "save clipped and empty clear frame");

    method(0x032C, 1);
    method(0x0364, 0x202);
    method(0x0368, 0x7B);
    method(0x036C, 0xFF);
    method(0x0360, 0);
    draw(8, near_quad, green, uv, 4, vb);
    REQUIRE(save_frame(f, b), "save empty-clear depth and stencil frame");

    clear_rect(0, 0, 63, 63);
    clear(0xF3, 0xFF000000u, 0xFFFFFF55u);
    clear_rect(16, 16, 31, 31);
    clear(1, 0xFFFFFFFFu, 0x40000099u);
    method(0x0368, 0x55);
    draw(8, mid_quad, green, uv, 4, vb);
    REQUIRE(save_frame(f, b), "save partial-depth frame");

    clear_rect(0, 0, 63, 63);
    clear(0xF0, 0xFF000000u, 0);
    method(0x030C, 0);
    draw(8, near_quad, green, uv, 4, vb);
    REQUIRE(save_frame(f, b), "save depth-clear-preserved-stencil frame");

    clear(0xF3, 0xFF000000u, 0xFFFFFF44u);
    clear_rect(16, 16, 31, 31);
    clear(2, 0xFFFFFFFFu, 0x00000033u);
    method(0x030C, 1);
    method(0x0368, 0x33);
    draw(8, mid_quad, green, uv, 4, vb);
    REQUIRE(save_frame(f, b), "save partial-stencil frame");

    clear_rect(0, 0, 63, 63);
    clear(0xF0, 0xFF000000u, 0);
    method(0x0368, 0x44);
    draw(8, mid_quad, green, uv, 4, vb);
    REQUIRE(save_frame(f, b), "save stencil outside clear frame");
    method(0x032C, 0);
    method(0x030C, 0);

    clear(0xF0, 0xFF223344u, 0);
    method(0x0200, 32u << 16);
    method(0x0204, 32u << 16);
    method(0x0208, 0x2128);
    clear_rect(3, 5, 6, 7);
    clear(0xF0, 0xFFEEEEEEu, 0);
    surface(b, B_SIZE, z);
    REQUIRE(save_frame(f, b), "save two-axis AA clear frame");

    clear_rect(0, 0, 63, 63);
    clear(0xF0, 0xFF223344u, 0);
    method(0x0200, 32u << 16);
    method(0x0204, 64u << 16);
    method(0x0208, 0x1128);
    clear_rect(3, 5, 6, 7);
    clear(0xF0, 0xFFEEEEEEu, 0);
    surface(b, B_SIZE, z);
    REQUIRE(save_frame(f, b), "save horizontal AA clear frame");

    clear_rect(0, 0, 63, 63);
    clear(0xF0, 0xFF334455u, 0);
    method(0x0200, 32u << 16);
    method(0x0204, 32u << 16);
    clear_rect(40, 40, 47, 47);
    clear(0xF0, 0xFF0000FFu, 0);
    surface(b, B_SIZE, z);
    REQUIRE(save_frame(f, b), "save clear beyond draw clip frame");

    method(0x0208, 0x118);
    clear_rect(0, 0, 63, 63);
    clear(0xF1, 0xFF000000u, 0xFFFFu);
    clear_rect(16, 16, 31, 31);
    clear(1, 0, 0x4000u);
    method(0x030C, 1);
    draw(8, z16_quad, green, uv, 4, vb);
    surface(b, B_SIZE, z);
    REQUIRE(save_frame(f, b), "save partial Z16 clear frame");
    method(0x030C, 0);

    method(0x02B4, 0);
    method(0x02C0, bounds(0, 3));
    method(0x02E0, bounds(0, 3));
    clear_rect(0, 0, 63, 63);
    clear(0xF0, 0xFF000000u, 0);
    clear_rect(10, 10, 19, 19);
    clear(0xF0, 0xFFFF0000u, 0);
    draw(8, near_quad, green, uv, 4, vb);
    REQUIRE(save_frame(f, b), "save clear and extended window clip frame");

    clear_rect(0, 0, 63, 63);
    clear(0xF0, 0xFF000000u, 0);
    clear_rect(40, 40, 47, 47);
    clear(0xF0, 0xFF0000FFu, 0);
    screen_quad(0xFF0000FFu);
    REQUIRE(save_frame(f, b), "save clear and base window clip frame");

    REQUIRE(fclose(f) == 0, "close rectangular clear frames");
    puts("rectangular clear frames 16");
    return 1;
}

static int scene_window_clip(const char *out_path, int program)
{
    static const Pos p[4] = {{0, 0, 1, 1}, {64, 0, 1, 1},
                             {64, 64, 1, 1}, {0, 64, 1, 1}};
    static const Pos near_quad[4] = {{0, 0, 0.25f, 1}, {64, 0, 0.25f, 1},
                                     {64, 64, 0.25f, 1}, {0, 64, 0.25f, 1}};
    static const Pos far_quad[4] = {{0, 0, 0.5f, 1}, {64, 0, 0.5f, 1},
                                    {64, 64, 0.5f, 1}, {0, 64, 0.5f, 1}};
    static const uint32_t white[4] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    static const uint32_t green[4] = {0xFF00FF00u, 0xFF00FF00u, 0xFF00FF00u, 0xFF00FF00u};
    static const float uv[4][2] = {{0, 0}, {0, 0}, {0, 0}, {0, 0}};
    uint32_t b = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t z = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t vb = xbox_ContiguousAlloc(0x1000, 4096);
    FILE *f = fopen(out_path, "wb");
    unsigned i;

    REQUIRE(b && z && vb && f, "initialize clipping fixture");
    identity_matrix();
    if (program)
        load_program();
    surface(b, B_SIZE, 0);
    combiners(0);

    method(0x02C0, bounds(4, 11));                   /* one axis is not enough */
    clear(0xF0, 0xFF000000u, 0);
    screen_quad(0xFFFFFFFFu);
    REQUIRE(save_frame(f, b), "save incomplete-axis frame");

    method(0x02E0, bounds(4, 11));
    clear(0xF0, 0xFF112233u, 0);                   /* clears ignore window clipping */
    REQUIRE(save_frame(f, b), "save clear frame");

    clear(0xF0, 0xFF000000u, 0);
    screen_quad(0xFFFFFFFFu);
    REQUIRE(save_frame(f, b), "save base inclusive frame");

    method(0x02C4, bounds(20, 27));
    method(0x02E4, bounds(4, 11));
    clear(0xF0, 0xFF000000u, 0);
    draw(8, p, white, uv, 4, vb);
    REQUIRE(save_frame(f, b), "save extended union frame");

    method(0x02B4, 1);
    clear(0xF0, 0xFF000000u, 0);
    screen_quad(0xFFFFFFFFu);
    REQUIRE(save_frame(f, b), "save base exclusive frame");

    method(0x02B4, 0);
    method(0x02C0, bounds(4, 11));
    method(0x02E0, bounds(4, 11));
    clear(0xF0, 0xFF000000u, 0);
    screen_quad(0xFF0000FFu);                       /* immediate colour is ABGR */
    method(0x02C0, bounds(20, 27));
    draw(8, p, green, uv, 4, vb);
    REQUIRE(save_frame(f, b), "save changed-state frame");

    method(0x0200, 32u << 16);
    method(0x0204, 64u << 16);
    method(0x0208, 0x1128);                         /* horizontal 2x AA */
    method(0x020C, B_SIZE * 4);
    method(0x02C0, bounds(4, 7));
    method(0x02E0, bounds(5, 7));
    clear(0xF0, 0xFF000000u, 0);
    screen_quad(0xFFFFFFFFu);
    REQUIRE(save_frame(f, b), "save horizontal AA frame");

    method(0x0204, 32u << 16);
    method(0x0208, 0x2128);                         /* horizontal and vertical 2x AA */
    clear(0xF0, 0xFF000000u, 0);
    draw(8, p, white, uv, 4, vb);
    REQUIRE(save_frame(f, b), "save two-axis AA frame");

    surface(b, B_SIZE, 0);
    for (i = 0; i < 8; ++i) {
        method(0x02C0 + i * 4, bounds(2 + 7 * i, 4 + 7 * i));
        method(0x02E0 + i * 4, bounds(20, 22));
    }
    clear(0xF0, 0xFF000000u, 0);
    draw(8, p, white, uv, 4, vb);
    REQUIRE(save_frame(f, b), "save eight-rectangle frame");
    method(0x02B4, 1);
    clear(0xF0, 0xFF000000u, 0);
    screen_quad(0xFFFFFFFFu);
    REQUIRE(save_frame(f, b), "save eight-rectangle exclusive frame");

    method(0x02B4, 0);
    method(0x02C0, bounds(30, 29));
    method(0x02E0, bounds(0, 63));
    clear(0xF0, 0xFF000000u, 0);
    screen_quad(0xFFFFFFFFu);
    REQUIRE(save_frame(f, b), "save empty inclusive frame");
    method(0x02B4, 1);
    clear(0xF0, 0xFF000000u, 0);
    draw(8, p, white, uv, 4, vb);
    REQUIRE(save_frame(f, b), "save empty exclusive frame");

    method(0x02B4, 0);
    method(0x02C0, bounds(0, 0));
    method(0x02E0, bounds(0, 0));
    method(0x02C4, bounds(63, 63));
    method(0x02E4, bounds(63, 63));
    clear(0xF0, 0xFF000000u, 0);
    screen_quad(0xFFFFFFFFu);
    REQUIRE(save_frame(f, b), "save inclusive one-pixel corners");
    method(0x02B4, 1);
    clear(0xF0, 0xFF000000u, 0);
    draw(8, p, white, uv, 4, vb);
    REQUIRE(save_frame(f, b), "save exclusive one-pixel corners");

    method(0x02B4, 0);
    method(0x02C0, bounds(60, 70));
    method(0x02E0, bounds(60, 70));
    method(0x02C4, bounds(3, 6));
    method(0x02E4, bounds(30, 35));
    clear(0xF0, 0xFF000000u, 0);
    draw(8, p, white, uv, 4, vb);
    REQUIRE(save_frame(f, b), "save rectangles crossing surface edges");
    method(0x02C0, bounds(10, 20));
    method(0x02E0, bounds(10, 20));
    method(0x02C4, bounds(15, 25));
    method(0x02E4, bounds(15, 25));
    clear(0xF0, 0xFF000000u, 0);
    screen_quad(0xFFFFFFFFu);
    REQUIRE(save_frame(f, b), "save overlapping rectangle union");

    surface(b, B_SIZE, z);
    method(0x02C0, bounds(10, 19));
    method(0x02E0, bounds(10, 19));
    method(0x030C, 1);
    method(0x0354, 0x201);
    method(0x035C, 1);
    clear(0xF3, 0xFF000000u, 0xFFFFFF00u);
    draw(8, near_quad, white, uv, 4, vb);
    method(0x02C0, bounds(0, 63));
    method(0x02E0, bounds(0, 63));
    draw(8, far_quad, green, uv, 4, vb);
    REQUIRE(save_frame(f, b), "save clipped depth-write frame");

    method(0x030C, 0);
    method(0x035C, 0);
    method(0x032C, 1);
    method(0x0360, 0xFF);
    method(0x0364, 0x207);
    method(0x0368, 0x5A);
    method(0x036C, 0xFF);
    method(0x0370, 0x1E00);
    method(0x0374, 0x1E00);
    method(0x0378, 0x1E01);
    clear(0xF3, 0xFF000000u, 0xFFFFFF00u);
    method(0x02C0, bounds(10, 19));
    method(0x02E0, bounds(10, 19));
    draw(8, p, white, uv, 4, vb);
    method(0x02C0, bounds(0, 63));
    method(0x02E0, bounds(0, 63));
    method(0x0364, 0x202);
    method(0x0378, 0x1E00);
    draw(8, p, green, uv, 4, vb);
    REQUIRE(save_frame(f, b), "save clipped stencil-write frame");
    REQUIRE(fclose(f) == 0, "close clipping frames");
    puts("window clip frames 18");
    return 1;
}

static void texture_depth(uint32_t va, unsigned width, unsigned height, unsigned pitch)
{
    texture_linear_stage(0, va, width, height, pitch, 0x2E);
}

static void texture_packed_depth(uint32_t va, unsigned width, unsigned height, unsigned pitch)
{
    texture_linear_stage(0, va, width, height, pitch, 0x41);
}

static int scene_hud_near(const char *out_path)
{
    static const Pos glow[4] = {{0, 0, 0, 240}, {64, 0, 0, 240},
                                {64, 64, 0, 240}, {0, 64, 0, 240}};
    static const Pos hud[4] = {{4, 4, 0, 120}, {20, 4, 0, 120},
                               {20, 20, 0, 120}, {4, 20, 0, 120}};
    static const Pos positive[4] = {{44, 4, 1, 1}, {60, 4, 1, 1},
                                    {60, 20, 1, 1}, {44, 20, 1, 1}};
    static const Pos negative[4] = {{44, 44, -0.25f, 1}, {60, 44, -0.25f, 1},
                                    {60, 60, -0.25f, 1}, {44, 60, -0.25f, 1}};
    static const uint32_t gray[4] = {0xFF404040u, 0xFF404040u, 0xFF404040u, 0xFF404040u};
    static const uint32_t red[4] = {0xFFFF0000u, 0xFFFF0000u, 0xFFFF0000u, 0xFFFF0000u};
    static const uint32_t green[4] = {0xFF00FF00u, 0xFF00FF00u, 0xFF00FF00u, 0xFF00FF00u};
    static const uint32_t blue[4] = {0xFF0000FFu, 0xFF0000FFu, 0xFF0000FFu, 0xFF0000FFu};
    static const float uv[4][2] = {{0, 0}, {0, 0}, {0, 0}, {0, 0}};
    static const float offsets[2] = {0.5f, -0.5f};
    uint32_t b = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t vb = xbox_ContiguousAlloc(0x1000, 4096);
    FILE *f = fopen(out_path, "wb");
    unsigned i;

    REQUIRE(b && vb && f, "initialize HUD and glow near-plane fixture");
    identity_matrix();
    load_program();
    surface(b, B_SIZE, 0);
    combiners(0);
    method(0x030C, 0);
    method(0x0358, 0x01010101);
    for (i = 0; i < 2; i++) {
        method_float(0x0A28, offsets[i]);
        clear(0xF0, 0xFF606060u, 0);
        method(0x0304, 1);
        method(0x0344, 1);
        method(0x0348, 1);
        draw(8, glow, gray, uv, 4, vb);
        method(0x0304, 0);
        draw(8, hud, red, uv, 4, vb);
        draw(8, positive, green, uv, 4, vb);
        draw(8, negative, blue, uv, 4, vb);
        REQUIRE(save_frame(f, b), "save HUD and glow near-plane frame");
    }
    REQUIRE(fclose(f) == 0, "close HUD and glow near-plane frames");
    puts("HUD and glow near-plane frames 2");
    return 1;
}

/* A programmable triangle reaching behind the eye: two corners in front at
 * w = 4 with diffuse red 0.6, one behind at w = -1 with red 1.0. Clipped at
 * w = 1e-3 in clip space, as the CPU clipper does, the new corners take
 * red 0.92 and project some 46000 rows down, so every visible pixel below
 * the front edge stays within a hair of 0.6. A hardware clipper extrapolates
 * a noperspective output from where the corner behind the eye projects
 * (32, -32), which dimmed the bottom rows towards 0.33 here and turned the
 * title's ground fog-coloured. */
static int scene_wplane(const char *out_path)
{
    static const Pos tri[3] = {{16, 25.6f, 0.5f, 4}, {48, 25.6f, 0.5f, 4},
                               {32, -32, 0.5f, -1}};
    static const uint32_t red[3] = {0xFF990000u, 0xFF990000u, 0xFFFF0000u};
    static const float uv[3][2] = {{0, 0}, {0, 0}, {0, 0}};
    uint32_t b = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t vb = xbox_ContiguousAlloc(0x1000, 4096);
    FILE *f = fopen(out_path, "wb");

    REQUIRE(b && vb && f, "initialize w-plane fixture");
    identity_matrix();
    load_program();
    surface(b, B_SIZE, 0);
    combiners(0);
    method(0x030C, 0);
    method(0x0358, 0x01010101);
    clear(0xF0, 0xFF000000u, 0);
    method(0x0304, 0);
    draw(5, tri, red, uv, 3, vb);
    REQUIRE(save_frame(f, b), "save w-plane frame");
    REQUIRE(fclose(f) == 0, "close w-plane frame");
    puts("w-plane frame 1");
    return 1;
}

static void glare_combiners(void)
{
    static const uint32_t color_icw[5] = {
        0xC1C80000u, 0xD9209D40u, 0xC820C020u, 0xCCD80000u, 0xCC200000u
    };
    static const uint32_t alpha_icw[5] = {
        0, 0xD9309D50u, 0xD830D030u, 0xDCD81010u, 0
    };
    static const uint32_t color_ocw[5] = {
        0x000820D0u, 0x00000C00u, 0x00004C00u, 0x000000C0u, 0x000820D0u
    };
    static const uint32_t alpha_ocw[5] = {
        0, 0x00000C00u, 0x00004C00u, 0x000000C0u, 0
    };
    unsigned i;

    for (i = 0; i < 5; i++) {
        method(0x0AC0 + i * 4, color_icw[i]);
        method(0x0260 + i * 4, alpha_icw[i]);
        method(0x1E40 + i * 4, color_ocw[i]);
        method(0x0AA0 + i * 4, alpha_ocw[i]);
        method(0x0A60 + i * 4, i == 0 ? 0x004C961Du : 0);
        method(0x0A80 + i * 4, 0);
    }
    method(0x0288, 0x0C040000u);
    method(0x028C, 0x00001D80u);
    method(0x1E60, 0x00011105u);
    method(0x1E70, 0x00000021u);
}

static int scene_glare_threshold(const char *out_path, int program)
{
    static const struct { uint32_t argb; uint8_t stencil; } cases[] = {
        {0xFF202020u, 0xC0}, {0xFFA0A0A0u, 0xC0}, {0xFFA0A0A0u, 0x40},
        {0xFFE0E0E0u, 0xC0}, {0xFFA0A0A0u, 0xA1}, {0xFFA0A0A0u, 0x9F},
        {0xFFE02010u, 0x60}, {0xFFE02010u, 0x50}, {0x80A0A0A0u, 0x40}
    };
    static const Pos full[4] = {{0, 0, 0, 1}, {64, 0, 0, 1},
                                 {64, 64, 0, 1}, {0, 64, 0, 1}};
    static const uint32_t white[4] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    static const float uv[4][2] = {{0, 0}, {64, 0}, {64, 64}, {0, 64}};
    uint32_t scene = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t bright = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t z = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t vb = xbox_ContiguousAlloc(0x1000, 4096);
    FILE *f = fopen(out_path, "wb");
    unsigned i;

    REQUIRE(scene && bright && z && vb && f, "initialize glare threshold fixture");
    memset(guest(z), 0, B_SIZE * B_SIZE * 4);
    identity_matrix();
    if (program)
        load_program();
    method(0x030C, 0);
    method(0x035C, 0);
    method(0x0358, 0x01010101);
    for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        surface(scene, B_SIZE, z);
        clear(0xF3, cases[i].argb, 0xFFFFFF00u | cases[i].stencil);
        REQUIRE(((const uint32_t *)guest(z))[0] == 0,
                "fixture requires stale zero guest depth and stencil");

        surface(bright, B_SIZE, 0);
        clear(0xF0, 0xFF000000u, 0);
        texture_linear(scene, B_SIZE);
        texture_linear_stage(1, z, B_SIZE, B_SIZE, B_SIZE * 4, 0x41);
        glare_combiners();
        method(0x0304, 1);
        method(0x0344, 1);
        method(0x0348, 0);
        draw(8, full, white, uv, 4, vb);
        REQUIRE(save_frame(f, bright), "save glare bright-pass frame");

        surface(scene, B_SIZE, z);
        texture_linear(bright, B_SIZE);
        combiners(1);
        method(0x0304, 1);
        method(0x0344, 1);
        method(0x0348, 1);
        draw(8, full, white, uv, 4, vb);
        REQUIRE(save_frame(f, scene), "save glare composite frame");
    }
    REQUIRE(fclose(f) == 0, "close glare threshold frames");
    puts("glare threshold frames 18");
    return 1;
}

static int scene_stencil_texture(const char *out_path, int program, int mip_probe)
{
    static const Pos full[4] = {{0, 0, 0, 1}, {64, 0, 0, 1},
                                 {64, 64, 0, 1}, {0, 64, 0, 1}};
    static const Pos left[4] = {{0, 0, 0, 1}, {32, 0, 0, 1},
                                 {32, 64, 0, 1}, {0, 64, 0, 1}};
    static const uint32_t white[4] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    static const float uv[4][2] = {{0, 0}, {64, 0}, {64, 64}, {0, 64}};
    static const float middle[4][2] = {{32, 32}, {32, 32}, {32, 32}, {32, 32}};
    uint32_t b = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t z = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t other_z = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t growth_z = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t small_b = xbox_ContiguousAlloc(A_SIZE * A_SIZE * 4, 4096);
    uint32_t ordinary = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t vb = xbox_ContiguousAlloc(0x1000, 4096);
    FILE *f = fopen(out_path, "wb");
    unsigned x, y;

    REQUIRE(b && z && other_z && growth_z && small_b && ordinary && vb && f,
            "initialize packed depth fixture");
    for (y = 0; y < B_SIZE; ++y)
        for (x = 0; x < B_SIZE; ++x) {
            ((uint32_t *)guest(z))[y * B_SIZE + x] =
                x < B_SIZE / 2 ? 0x12345600u : 0x89ABCD5Fu;
            ((uint32_t *)guest(ordinary))[y * B_SIZE + x] = 0x11223344u;
        }
    identity_matrix();
    if (program)
        load_program();
    method(0x030C, 0);
    method(0x035C, 0);
    surface(b, B_SIZE, z);
    texture_packed_depth(z, B_SIZE, B_SIZE, B_SIZE * 4);
    combiners(1);
    clear(0xF0, 0xFF000000u, 0);
    draw(8, full, white, uv, 4, vb);
    REQUIRE(save_frame(f, b), "save guest-seeded packed depth frame");

    clear(3, 0, 0xC040807Bu);
    clear(0xF0, 0xFF000000u, 0);
    draw(8, full, white, uv, 4, vb);
    REQUIRE(save_frame(f, b), "save GPU-cleared packed depth frame");

    clear_rect(0, 0, 31, 63);
    clear(2, 0, 0x0000005Fu);
    clear_rect(0, 0, 63, 63);
    clear(0xF0, 0xFF000000u, 0);
    draw(8, full, white, uv, 4, vb);
    REQUIRE(save_frame(f, b), "save partial stencil clear frame");

    surface(b, B_SIZE, other_z);
    clear(0xF3, 0xFF000000u, 0x444444FFu);
    draw(8, full, white, uv, 4, vb);
    REQUIRE(save_frame(f, b), "save unbound packed depth frame");
    clear(0xF0, 0xFF000000u, 0);
    draw(8, full, white, uv, 4, vb);
    REQUIRE(save_frame(f, b), "save reused packed depth frame");

    surface(b, B_SIZE, z);
    combiners(0);
    method(0x032C, 1);
    method(0x0360, 0xFF);
    method(0x0364, 0x207);
    method(0x0368, 0x33);
    method(0x036C, 0xFF);
    method(0x0370, 0x1E00);
    method(0x0374, 0x1E00);
    method(0x0378, 0x1E01);
    draw(8, left, white, uv, 4, vb);
    method(0x032C, 0);
    surface(b, B_SIZE, other_z);
    combiners(1);
    clear(0xF0, 0xFF000000u, 0);
    draw(8, full, white, uv, 4, vb);
    REQUIRE(save_frame(f, b), "save GPU-written stencil frame");

    method(0x1B14, 2u << 24 | 2u << 16);
    clear(0xF0, 0xFF000000u, 0);
    draw(8, full, white, middle, 4, vb);
    REQUIRE(save_frame(f, b), "save filtered packed depth frame");

    texture_packed_depth(ordinary, B_SIZE, B_SIZE, B_SIZE * 4);
    clear(0xF0, 0xFF000000u, 0);
    draw(8, full, white, uv, 4, vb);
    REQUIRE(save_frame(f, b), "save ordinary 0x41 texture frame");

    texture_packed_depth(z + 4, B_SIZE, B_SIZE, B_SIZE * 4);
    clear(0xF0, 0xFF000000u, 0);
    draw(8, full, white, uv, 4, vb);
    REQUIRE(save_frame(f, b), "save overlapping packed depth rejection frame");
    texture_packed_depth(z, B_SIZE, B_SIZE, B_SIZE * 4 + 4);
    clear(0xF0, 0xFF000000u, 0);
    draw(8, full, white, uv, 4, vb);
    REQUIRE(save_frame(f, b), "save packed depth pitch rejection frame");

    surface(small_b, A_SIZE, growth_z);
    clear(0xF3, 0xFF000000u, 0xAABBCCDDu);
    surface(b, B_SIZE, growth_z);
    clear(1, 0, 0x44556600u);
    texture_packed_depth(growth_z, B_SIZE, B_SIZE, B_SIZE * 4);
    clear(0xF0, 0xFF000000u, 0);
    draw(8, full, white, uv, 4, vb);
    REQUIRE(save_frame(f, b), "save uninitialized stencil rejection frame");
    clear(3, 0, 0x445566FFu);
    draw(8, full, white, uv, 4, vb);
    REQUIRE(save_frame(f, b), "save fully reinitialized depth and stencil frame");

    if (program)
        method(0x1E94, 0);
    clear(0xF0, 0xFF000000u, 0);
    screen_quad(0xFFFFFFFFu);
    REQUIRE(save_frame(f, b), "save base packed depth frame");
    if (mip_probe) {
        surface(b, B_SIZE, other_z);
        texture_packed_depth(z, B_SIZE, B_SIZE, B_SIZE * 4);
        method(0x1B04, 2u << 4 | 0x41u << 8 | 2u << 16);
        combiners(1);
        draw(8, full, white, uv, 4, vb);
    }
    REQUIRE(fclose(f) == 0, "close packed depth frames");
    puts("packed depth frames 13");
    return 1;
}

/* A depth buffer read as linear colour format 0x12 or 0x1E must see the same
 * D24S8 word the CPU path's zbuf_word returns: A = depth high, R = mid,
 * G = low, B = stencil (0x1E forces A = 255). Switching formats at one depth
 * revision must not reuse another format's cached conversion. */
static int scene_stencil_color_texture(const char *out_path, int program)
{
    static const Pos full[4] = {{0, 0, 0, 1}, {64, 0, 0, 1},
                                 {64, 64, 0, 1}, {0, 64, 0, 1}};
    static const uint32_t white[4] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    static const float uv[4][2] = {{0, 0}, {64, 0}, {64, 64}, {0, 64}};
    static const uint32_t formats[3] = {0x12, 0x1E, 0x41};
    uint32_t b = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t z = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t ordinary = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t vb = xbox_ContiguousAlloc(0x1000, 4096);
    FILE *f = fopen(out_path, "wb");
    unsigned x, y, i;

    REQUIRE(b && z && ordinary && vb && f, "initialize colour-format depth fixture");
    for (y = 0; y < B_SIZE; ++y)
        for (x = 0; x < B_SIZE; ++x) {
            ((uint32_t *)guest(z))[y * B_SIZE + x] =
                x < B_SIZE / 2 ? 0x12345600u : 0x89ABCD5Fu;
            ((uint32_t *)guest(ordinary))[y * B_SIZE + x] = 0x11223344u;
        }
    identity_matrix();
    if (program)
        load_program();
    method(0x030C, 0);
    method(0x035C, 0);
    surface(b, B_SIZE, z);
    combiners(1);
    for (i = 0; i < 3; ++i) {
        texture_linear_stage(0, z, B_SIZE, B_SIZE, B_SIZE * 4, formats[i]);
        clear(0xF0, 0xFF000000u, 0);
        draw(8, full, white, uv, 4, vb);
        REQUIRE(save_frame(f, b), "save guest-seeded colour-format depth frame");
    }

    clear(3, 0, 0xC040807Bu);
    texture_linear_stage(0, z, B_SIZE, B_SIZE, B_SIZE * 4, 0x12);
    clear(0xF0, 0xFF000000u, 0);
    draw(8, full, white, uv, 4, vb);
    REQUIRE(save_frame(f, b), "save GPU-cleared 0x12 depth frame");

    texture_linear_stage(0, ordinary, B_SIZE, B_SIZE, B_SIZE * 4, 0x12);
    clear(0xF0, 0xFF000000u, 0);
    draw(8, full, white, uv, 4, vb);
    REQUIRE(save_frame(f, b), "save ordinary 0x12 texture frame");
    REQUIRE(fclose(f) == 0, "close colour-format depth frames");
    puts("colour-format depth frames 5");
    return 1;
}

static int scene_depth_ownership(const char *out_path, int program, int depth_alias)
{
    static const Pos full[4] = {{0, 0, 0, 1}, {64, 0, 0, 1},
                                 {64, 64, 0, 1}, {0, 64, 0, 1}};
    static const uint32_t white[4] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    static const float uv[4][2] = {{0, 0}, {64, 0}, {64, 64}, {0, 64}};
    const uint32_t bytes = B_SIZE * B_SIZE * 4;
    uint32_t color = xbox_ContiguousAlloc(bytes, 4096);
    uint32_t depth = xbox_ContiguousAlloc(bytes * 2, 4096);
    uint32_t other_z = xbox_ContiguousAlloc(bytes, 4096);
    uint32_t transition = xbox_ContiguousAlloc(bytes, 4096);
    uint32_t dirty_color = xbox_ContiguousAlloc(bytes, 4096);
    uint32_t clean_depth = xbox_ContiguousAlloc(bytes, 4096);
    uint32_t guard_depth = xbox_ContiguousAlloc(bytes, 4096);
    uint32_t bounds_depth = xbox_ContiguousAlloc(bytes, 4096);
    uint32_t padded_depth = xbox_ContiguousAlloc(B_SIZE * (B_SIZE * 4 + 16), 4096);
    uint32_t vb = xbox_ContiguousAlloc(4096, 4096);
    uint32_t old_depth, short_depth, remaining;
    BruteforceD3D11PipelineStats before, after;
    Nv2aTexture texture, shadow, padded, clean_texture;
    MEMORY_BASIC_INFORMATION guard;
    DWORD old_protect, ignored;
    unsigned x, y, levels;
    FILE *f = fopen(out_path, "wb");

    REQUIRE(color && depth && other_z && transition && dirty_color && clean_depth &&
            guard_depth && bounds_depth && padded_depth && vb && f,
            "allocate depth ownership fixture");
    for (y = 0; y < B_SIZE; ++y)
        for (x = 0; x < B_SIZE; ++x)
            ((uint32_t *)guest(depth))[y * B_SIZE + x] = 0x11223344u;
    memset(&texture, 0, sizeof texture);
    texture.offset = depth;
    texture.width = texture.height = B_SIZE;
    texture.pitch = B_SIZE * 4;
    texture.color = 0x41;
    texture.levels = 1;
    shadow = texture;
    shadow.color = 0x2E;
    identity_matrix();
    if (program) load_program();
    method(0x030C, 0);
    method(0x035C, 0);
    method(0x032C, 0);
    surface(color, B_SIZE, depth);
    clear_rect(0, 0, 63, 63);
    combiners(0);
    draw(8, full, white, uv, 4, vb);
    REQUIRE(bruteforce_d3d11_test_pipeline(color, depth, &before) &&
            !before.depth_gpu_dirty && before.depth_initialized == 3,
            "guest seed starts with a clean depth owner");
    texture_packed_depth(depth, B_SIZE, B_SIZE, B_SIZE * 4);
    combiners(1);
    clear(0xF0, 0xFF000000u, 0);
    draw(8, full, white, uv, 4, vb);
    REQUIRE(save_frame(f, color), "save initial checked depth seed");
    REQUIRE(bruteforce_d3d11_test_pipeline(color, depth, &before) && before.packed_valid,
            "initial packed conversion is cached");
    for (y = 0; y < B_SIZE; ++y)
        for (x = 0; x < B_SIZE / 2; ++x)
            ((uint32_t *)guest(depth))[y * B_SIZE + x] = 0x55667788u;
    bruteforce_d3d11_test_fail("depth-seed-race", 1);
    REQUIRE(!bruteforce_d3d11_test_texture(&texture, 0, 0, &levels) &&
            bruteforce_d3d11_test_pipeline(color, depth, &after) &&
            after.depth_conflict && after.depth_revision == before.depth_revision,
            "a raced seed retains the old owner and rejects its stale conversion");
    REQUIRE(bruteforce_d3d11_test_texture(&texture, 0, 0, &levels) &&
            bruteforce_d3d11_test_pipeline(color, depth, &after) &&
            after.depth_revision != before.depth_revision &&
            after.stencil_conversions == before.stencil_conversions + 1 &&
            !after.depth_gpu_dirty && !after.depth_conflict,
            "guest changes transactionally reseed clean depth and invalidate conversion");
    clear(0xF0, 0xFF000000u, 0);
    draw(8, full, white, uv, 4, vb);
    REQUIRE(save_frame(f, color), "save partially rewritten guest seed");

    clear(3, 0, 0xA1B2C3D4u);
    clear(0xF0, 0xFF000000u, 0);
    draw(8, full, white, uv, 4, vb);
    REQUIRE(save_frame(f, color), "save GPU-owned depth");
    REQUIRE(bruteforce_d3d11_test_pipeline(color, depth, &before) && before.depth_gpu_dirty,
            "GPU clear owns the depth planes");
    ((uint32_t *)guest(depth))[0] ^= 0x00000100u;
    clear(0xF0, 0xFF19334Du, 0);
    draw(8, full, white, uv, 4, vb);
    REQUIRE(save_frame(f, color), "save rejected conflicting draw");
    REQUIRE(!bruteforce_d3d11_test_texture(&texture, 0, 0, &levels) &&
            (!depth_alias || !bruteforce_d3d11_test_texture(&shadow, 0, 0, &levels)) &&
            bruteforce_d3d11_test_pipeline(color, depth, &after) &&
            after.depth_conflict && after.depth_revision == before.depth_revision,
            "guest/GPU conflict rejects bound packed and depth views");
    clear_rect(0, 0, 31, 31);
    clear(3, 0, 0);
    clear_rect(0, 0, 63, 63);
    clear(1, 0, 0);
    REQUIRE(bruteforce_d3d11_test_pipeline(color, depth, &after) &&
            after.depth_conflict && after.depth_revision == before.depth_revision,
            "partial and single-plane clears cannot recover conflicting ownership");
    bruteforce_d3d11_test_fail("depth-baseline-race", 1);
    clear(3, 0, 0xDEADBEEFu);
    REQUIRE(bruteforce_d3d11_test_pipeline(color, depth, &after) &&
            after.depth_conflict && after.depth_revision == before.depth_revision,
            "a raced full-clear baseline is not committed");
    clear(3, 0, 0xDEADBEEFu);
    REQUIRE(bruteforce_d3d11_test_pipeline(color, depth, &after) &&
            !after.depth_conflict && after.depth_initialized == 3 &&
            after.depth_revision == before.depth_revision + 1,
            "full depth and stencil clear establishes a fresh baseline");
    clear(0xF0, 0xFF000000u, 0);
    draw(8, full, white, uv, 4, vb);
    REQUIRE(save_frame(f, color), "save recovered packed depth");

    surface(color, B_SIZE, other_z);
    clear(0xF3, 0xFF000000u, 0x11111111u);
    ((uint32_t *)guest(depth))[B_SIZE * B_SIZE - 1] ^= 1u;
    clear(0xF0, 0xFF19334Du, 0);
    draw(8, full, white, uv, 4, vb);
    REQUIRE(save_frame(f, color), "save rejected unbound conflicting alias");
    REQUIRE(!bruteforce_d3d11_test_texture(&texture, 0, 0, &levels),
            "unbound conflicting depth cannot be sampled");
    surface(color, B_SIZE, depth);
    clear(3, 0, 0x2468AC5Au);
    clear(0xF0, 0xFF000000u, 0);
    draw(8, full, white, uv, 4, vb);
    REQUIRE(save_frame(f, color), "save recovered unbound depth");

    old_depth = depth;
    REQUIRE(xbox_ContiguousFree(depth), "free previous GPU depth allocation");
    REQUIRE(!bruteforce_d3d11_test_texture(&texture, 0, 0, &levels),
            "a freed GPU-owned depth allocation cannot be sampled");
    surface(color, B_SIZE, depth);
    clear(3, 0, 0);
    REQUIRE(bruteforce_d3d11_test_pipeline(color, depth, &after) && after.depth_conflict,
            "a full clear cannot recover a freed tracked allocation");
    depth = xbox_ContiguousAlloc(bytes * 2, 4096);
    REQUIRE(depth == old_depth, "reuse the old guest depth address");
    for (y = 0; y < B_SIZE * B_SIZE; ++y)
        ((uint32_t *)guest(depth))[y] = 0x778899AAu;
    texture.offset = shadow.offset = depth;
    surface(color, B_SIZE, depth);
    texture_packed_depth(depth, B_SIZE, B_SIZE, B_SIZE * 4);
    clear(0xF0, 0xFF000000u, 0);
    draw(8, full, white, uv, 4, vb);
    REQUIRE(save_frame(f, color), "save new allocation at reused depth address");
    REQUIRE(bruteforce_d3d11_test_pipeline(color, depth, &after) &&
            !after.depth_gpu_dirty && !after.depth_conflict,
            "new tracked allocation does not inherit old GPU ownership");

    surface(transition, B_SIZE, 0);
    clear(0xF0, 0xFF334455u, 0);
    REQUIRE(bruteforce_d3d11_test_pipeline(transition, 0, &after) && !after.gpu_dirty,
            "full color clear leaves a guest-coherent owner");
    surface(color, B_SIZE, transition);
    texture_packed_depth(transition, B_SIZE, B_SIZE, B_SIZE * 4);
    clear(0xF0, 0xFF000000u, 0);
    draw(8, full, white, uv, 4, vb);
    REQUIRE(save_frame(f, color), "save clean color-to-depth transition");

    surface(dirty_color, B_SIZE, 0);
    combiners(0);
    draw(8, full, white, uv, 4, vb);
    REQUIRE(bruteforce_d3d11_test_pipeline(dirty_color, 0, &after) && after.gpu_dirty,
            "create a GPU-owned color surface");
    surface(color, B_SIZE, dirty_color);
    clear(3, 0, 0);
    REQUIRE(!bruteforce_d3d11_test_pipeline(color, dirty_color, &after),
            "GPU-owned color cannot silently become depth");

    surface(color, B_SIZE, depth);
    clear(3, 0, 0x12345678u);
    REQUIRE(bruteforce_d3d11_test_texture(&texture, 0, 0, &levels) &&
            bruteforce_d3d11_test_pipeline(color, depth, &before) &&
            before.depth_gpu_dirty && before.packed_valid,
            "capture the dirty owner before unsupported layout transitions");
    method(0x0208, 0x118);                         /* linear Z16 */
    clear(0xF3, 0xFF123456u, 0);
    REQUIRE(bruteforce_d3d11_test_pipeline(color, depth, &after) &&
            after.depth_revision == before.depth_revision && after.packed_valid &&
            after.depth_gpu_dirty && !after.depth_conflict,
            "Z16 transition cannot discard or clear the dirty D24S8 owner");
    method(0x0208, 0x228);                         /* swizzled Z24S8 */
    clear(0xF3, 0xFF123456u, 0);
    REQUIRE(bruteforce_d3d11_test_pipeline(color, depth, &after) &&
            after.depth_revision == before.depth_revision && after.packed_valid &&
            after.depth_gpu_dirty && !after.depth_conflict,
            "swizzled transition cannot discard or clear the dirty D24S8 owner");
    surface(color, B_SIZE, depth);
    REQUIRE(bruteforce_d3d11_test_texture(&texture, 0, 0, &levels),
            "the original D24S8 owner remains available after rejected transitions");
    surface(depth + 4, B_SIZE, 0);
    clear(0xF0, 0xFF000000u, 0);
    REQUIRE(!bruteforce_d3d11_test_pipeline(depth + 4, 0, &after),
            "partial color alias cannot replace GPU-owned depth");
    surface(depth, B_SIZE, 0);
    clear(0xF0, 0xFF000000u, 0);
    REQUIRE(!bruteforce_d3d11_test_pipeline(depth, 0, &after),
            "exact color alias cannot replace GPU-owned depth");

    surface(color, B_SIZE, clean_depth);
    combiners(0);
    draw(8, full, white, uv, 4, vb);
    REQUIRE(bruteforce_d3d11_test_pipeline(color, clean_depth, &after) &&
            !after.depth_gpu_dirty, "create a clean depth owner");
    clean_texture = texture;
    clean_texture.offset = clean_depth;
    texture_packed_depth(clean_depth, B_SIZE, B_SIZE, B_SIZE * 4);
    REQUIRE(xbox_ContiguousFree(clean_depth) &&
            !bruteforce_d3d11_test_texture(&clean_texture, 0, 0, &levels),
            "a freed clean depth owner cannot be reseeded from unallocated bytes");
    surface(clean_depth, B_SIZE, 0);
    clear(0xF0, 0xFF556677u, 0);
    REQUIRE(!bruteforce_d3d11_test_pipeline(clean_depth, 0, &after),
            "a freed clean depth owner cannot become a color surface");
    REQUIRE(xbox_ContiguousAlloc(bytes, 4096) == clean_depth,
            "reuse the clean depth allocation");
    surface(color, B_SIZE, clean_depth);
    combiners(0);
    draw(8, full, white, uv, 4, vb);
    surface(clean_depth, B_SIZE, 0);
    clear(0xF0, 0xFF556677u, 0);
    REQUIRE(bruteforce_d3d11_test_pipeline(clean_depth, 0, &after) &&
            !bruteforce_d3d11_test_pipeline(0, clean_depth, &after),
            "clean depth may transition to a color owner");

    memset(guest(padded_depth), 0x5C, B_SIZE * (B_SIZE * 4 + 16));
    surface(color, B_SIZE, padded_depth);
    method(0x020C, B_SIZE * 4 | (B_SIZE * 4 + 16) << 16);
    draw(8, full, white, uv, 4, vb);
    padded = texture;
    padded.offset = padded_depth;
    padded.pitch = B_SIZE * 4 + 16;
    texture_packed_depth(padded_depth, B_SIZE, B_SIZE, padded.pitch);
    REQUIRE(bruteforce_d3d11_test_texture(&padded, 0, 0, &levels) &&
            bruteforce_d3d11_test_pipeline(color, padded_depth, &before) &&
            !before.depth_gpu_dirty, "capture padded clean depth");
    ((uint8_t *)guest(padded_depth))[B_SIZE * 4] ^= 1u;
    REQUIRE(bruteforce_d3d11_test_texture(&padded, 0, 0, &levels) &&
            bruteforce_d3d11_test_pipeline(color, padded_depth, &after) &&
            after.depth_revision != before.depth_revision,
            "a write in row padding invalidates the clean depth snapshot");
    clear(3, 0, 0x11223344u);
    ((uint8_t *)guest(padded_depth))[B_SIZE * 4 + 1] ^= 1u;
    REQUIRE(!bruteforce_d3d11_test_texture(&padded, 0, 0, &levels),
            "padding changes conflict with GPU-owned depth conservatively");
    clear(3, 0, 0x55667788u);
    REQUIRE(bruteforce_d3d11_test_texture(&padded, 0, 0, &levels),
            "full depth clear recovers a padded guest snapshot");

    REQUIRE(VirtualProtect(guest(guard_depth + 4096), 4096,
                           PAGE_READWRITE | PAGE_GUARD, &old_protect),
            "guard an interior depth page");
    surface(color, B_SIZE, guard_depth);
    clear(3, 0, 0x01020304u);
    REQUIRE(bruteforce_d3d11_test_pipeline(color, guard_depth, &after) &&
            after.depth_conflict &&
            VirtualQuery(guest(guard_depth + 4096), &guard, sizeof guard) == sizeof guard &&
            (guard.Protect & PAGE_GUARD), "guarded depth is rejected without consuming guard");
    REQUIRE(VirtualProtect(guest(guard_depth + 4096), 4096, old_protect, &ignored),
            "restore guarded depth page");
    clear(3, 0, 0x01020304u);
    REQUIRE(bruteforce_d3d11_test_pipeline(color, guard_depth, &after) &&
            !after.depth_conflict && after.depth_initialized == 3,
            "restored depth range accepts a full clear");

    REQUIRE(xbox_GuestBoundsRegister(bounds_depth, 4096), "register short depth bounds");
    surface(color, B_SIZE, bounds_depth);
    clear(3, 0, 0);
    REQUIRE(bruteforce_d3d11_test_pipeline(color, bounds_depth, &after) &&
            after.depth_conflict, "registered short depth range is rejected");
    REQUIRE(xbox_GuestBoundsUnregister(bounds_depth), "remove short depth bounds");
    clear(3, 0, 0x01020304u);
    REQUIRE(bruteforce_d3d11_test_pipeline(color, bounds_depth, &after) &&
            !after.depth_conflict, "valid range recovers after unregister and full clear");

    short_depth = xbox_ContiguousAlloc(4096, 4096);
    REQUIRE(short_depth && xbox_ContiguousBlockIdentity(short_depth, &remaining) && remaining == 4096,
            "allocate a genuinely short depth range");
    surface(color, B_SIZE, short_depth);
    clear(3, 0, 0);
    REQUIRE(bruteforce_d3d11_test_pipeline(color, short_depth, &after) &&
            after.depth_conflict, "short allocation cannot seed or clear a depth owner");
    REQUIRE(fclose(f) == 0, "close depth ownership frames");
    puts("depth ownership frames 9");
    return 1;
}

static int scene_depth_texture(const char *out_path, int program)
{
    static const uint32_t depths[3] = {0xC0000000u, 0x40000000u, 0x80000000u};
    static const Pos p[4] = {{0, 0, 0, 1}, {64, 0, 0, 1},
                             {64, 64, 0, 1}, {0, 64, 0, 1}};
    static const uint32_t white[4] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    static const float uv[4][4] = {{0, 0, 8388608.0f, 1}, {64, 0, 8388608.0f, 1},
                                   {64, 64, 8388608.0f, 1}, {0, 64, 8388608.0f, 1}};
    uint32_t b = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t z = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t other_z = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t cold_z = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t growth_z = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t small_b = xbox_ContiguousAlloc(A_SIZE * A_SIZE * 4, 4096);
    uint32_t vb = xbox_ContiguousAlloc(0x1000, 4096);
    FILE *f = fopen(out_path, "wb");
    unsigned func, depth, x, y;

    REQUIRE(b && z && other_z && cold_z && growth_z && small_b && vb && f,
            "initialize depth texture fixture");
    identity_matrix();
    if (program)
        load_program();
    surface(b, B_SIZE, z);
    texture_depth(z, B_SIZE, B_SIZE, B_SIZE * 4);
    combiners(1);
    method(0x1E70, 2);                               /* PROJECT3D */
    method(0x1E6C, 4);                               /* GREATER */
    method(0x030C, 1);
    method(0x0354, 0x207);                           /* ALWAYS: draw writes depth 0 */
    method(0x035C, 1);
    clear(0xF3, 0xFF000000u, 0xC0000000u);         /* depth 0.75 */
    draw_with_texcoords(8, p, white, &uv[0][0], 4, 4, vb);
    REQUIRE(save_frame(f, b), "save active-depth frame");

    method(0x030C, 0);
    method(0x035C, 0);
    clear(0xF0, 0xFF000000u, 0);
    draw_with_texcoords(8, p, white, &uv[0][0], 4, 4, vb);
    REQUIRE(save_frame(f, b), "save updated-depth frame");

    for (depth = 0; depth < 3; ++depth) {
        for (func = 0; func < 8; ++func) {
            clear(0xF3, 0xFF000000u, depths[depth]);
            method(0x1E6C, func);
            draw_with_texcoords(8, p, white, &uv[0][0], 4, 4, vb);
            REQUIRE(save_frame(f, b), "save shadow comparison frame");
        }
    }

    method(0x1E70, 1);                               /* PROJECT2D compares against zero */
    method(0x1E6C, 4);
    clear(0xF0, 0xFF000000u, 0);
    screen_quad(0xFFFFFFFFu);
    REQUIRE(save_frame(f, b), "save base depth frame");

    method(0x1E6C, 1);                               /* LESS than zero is false */
    clear(0xF0, 0xFF000000u, 0);
    screen_quad(0xFFFFFFFFu);
    REQUIRE(save_frame(f, b), "save base depth false frame");
    method(0x1E6C, 2);                               /* zero equals zero */
    clear(0xF3, 0xFF000000u, 0);
    screen_quad(0xFFFFFFFFu);
    REQUIRE(save_frame(f, b), "save base depth equal frame");

    clear(0xF3, 0xFF000000u, 0xC0000000u);
    surface(b, B_SIZE, other_z);                      /* sample a non-bound depth surface */
    clear(0xF3, 0xFF000000u, 0xC0000000u);
    method(0x1E70, 2);
    method(0x1E6C, 4);
    draw_with_texcoords(8, p, white, &uv[0][0], 4, 4, vb);
    REQUIRE(save_frame(f, b), "save unbound-depth frame");

    texture_depth(z, B_SIZE, B_SIZE, B_SIZE * 4 + 4);
    clear(0xF0, 0xFF000000u, 0);
    draw_with_texcoords(8, p, white, &uv[0][0], 4, 4, vb);
    REQUIRE(save_frame(f, b), "save incompatible-pitch frame");

    texture_depth(z, B_SIZE, B_SIZE - 1, B_SIZE * 4);
    clear(0xF0, 0xFF000000u, 0);
    draw_with_texcoords(8, p, white, &uv[0][0], 4, 4, vb);
    REQUIRE(save_frame(f, b), "save incompatible-size frame");

    texture_depth(z, B_SIZE, B_SIZE, B_SIZE * 4 + 4);
    method(0x1E70, 1);
    clear(0xF0, 0xFF000000u, 0);
    screen_quad(0xFFFFFFFFu);
    REQUIRE(save_frame(f, b), "save base incompatible-pitch frame");

    texture_depth(z, B_SIZE, B_SIZE, B_SIZE * 4);
    method(0x1E70, 3);                               /* unsupported CUBEMAP stage */
    clear(0xF0, 0xFF000000u, 0);
    draw_with_texcoords(8, p, white, &uv[0][0], 4, 4, vb);
    REQUIRE(save_frame(f, b), "save unsupported-depth-mode frame");

    texture_depth(z + 4, B_SIZE, B_SIZE, B_SIZE * 4);
    method(0x1E70, 2);
    clear(0xF0, 0xFF000000u, 0);
    draw_with_texcoords(8, p, white, &uv[0][0], 4, 4, vb);
    REQUIRE(save_frame(f, b), "save overlapping-depth-alias frame");

    texture_depth(z, B_SIZE, B_SIZE, B_SIZE * 4);
    method(0x1B04, 2u << 4 | 0x2Eu << 8 | 2u << 16);
    clear(0xF0, 0xFF000000u, 0);
    draw_with_texcoords(8, p, white, &uv[0][0], 4, 4, vb);
    REQUIRE(save_frame(f, b), "save depth-mipmap frame");

    method(0x1B04, 2u << 4 | 0x2Eu << 8 | 1u << 16 | 1u << 2);
    method(0x1E70, 1);
    clear(0xF0, 0xFF000000u, 0);
    draw_with_texcoords(8, p, white, &uv[0][0], 4, 4, vb);
    REQUIRE(save_frame(f, b), "save extended-depth-cube frame");
    /* Inline vertices are transformed in fixed-function mode (xboxrecomp
     * #359), so with the composite matrix set these quads take the extended
     * path rather than the screen-space base path. */
    if (program)
        method(0x1E94, 0);
    clear(0xF0, 0xFF000000u, 0);
    screen_quad(0xFFFFFFFFu);
    REQUIRE(save_frame(f, b), "save base-depth-cube frame");

    texture_depth(z, B_SIZE, B_SIZE, B_SIZE * 4);
    method(0x1E70, 2);
    clear(0xF0, 0xFF000000u, 0);
    screen_quad(0xFFFFFFFFu);
    REQUIRE(save_frame(f, b), "save inline-project3d frame");
    if (program)
        method(0x1E94, 2);

    clear(0xF0, 0xFF000000u, 0);                     /* the refused frame below stays black */
    surface(b, B_SIZE, z);
    method(0x0208, 0x118);                           /* Z16 cannot alias D24 texture */
    texture_depth(z, B_SIZE, B_SIZE, B_SIZE * 4);
    method(0x1E70, 2);
    clear(0xF3, 0xFF000000u, 0xC0000000u);
    draw_with_texcoords(8, p, white, &uv[0][0], 4, 4, vb);
    REQUIRE(save_frame(f, b), "save incompatible-format frame");

    for (y = 0; y < B_SIZE; ++y)
        for (x = 0; x < B_SIZE; ++x)
            ((uint32_t *)guest(cold_z))[y * B_SIZE + x] =
                x < B_SIZE / 2 ? 0x4000005Au : 0xC00000A5u;
    surface(b, B_SIZE, cold_z);
    texture_depth(cold_z, B_SIZE, B_SIZE, B_SIZE * 4);
    method(0x1E6C, 4);
    clear(0xF0, 0xFF000000u, 0);                   /* seed from guest; no depth clear */
    draw_with_texcoords(8, p, white, &uv[0][0], 4, 4, vb);
    REQUIRE(save_frame(f, b), "save guest-seeded depth frame");

    combiners(0);
    method(0x032C, 1);                               /* stencil EQUAL 0x5A */
    method(0x0364, 0x202);
    method(0x0368, 0x5A);
    method(0x036C, 0xFF);
    clear(0xF0, 0xFF000000u, 0);
    draw_with_texcoords(8, p, white, &uv[0][0], 4, 4, vb);
    REQUIRE(save_frame(f, b), "save guest-seeded stencil frame");
    method(0x032C, 0);

    surface(small_b, A_SIZE, growth_z);
    clear(0xF3, 0xFF000000u, 0xC0000000u);
    surface(b, B_SIZE, growth_z);
    texture_depth(growth_z, B_SIZE, B_SIZE, B_SIZE * 4);
    combiners(1);
    method(0x1E70, 2);
    method(0x1E6C, 4);
    clear_rect(0, 0, 31, 31);
    clear(1, 0, 0xC0000000u);
    clear_rect(0, 0, 63, 63);
    clear(0xF0, 0xFF000000u, 0);
    draw_with_texcoords(8, p, white, &uv[0][0], 4, 4, vb);
    REQUIRE(save_frame(f, b), "save partially-cleared resized-depth rejection frame");

    clear(0xF3, 0xFF000000u, 0xC0000000u);
    draw_with_texcoords(8, p, white, &uv[0][0], 4, 4, vb);
    REQUIRE(save_frame(f, b), "save fully-cleared resized-depth frame");

    surface(b, B_SIZE, growth_z);
    clear(0xF0, 0xFF000000u, 0);
    method(0x0208, 0x228);                           /* swizzled surface is not a linear alias */
    clear(0xF3, 0xFF000000u, 0xC0000000u);
    draw_with_texcoords(8, p, white, &uv[0][0], 4, 4, vb);
    REQUIRE(save_frame(f, b), "save swizzled-depth rejection frame");
    REQUIRE(fclose(f) == 0, "close depth texture frames");
    puts("depth texture frames 45");
    return 1;
}

static int test_surface_guard(const char *report, int invalid)
{
    uint32_t b = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    MEMORY_BASIC_INFORMATION first, excluded, last;
    char page[32];

    REQUIRE(b != 0, "allocate guarded surface");
    snprintf(page, sizeof page, "0x%08X", b + 4096);
    REQUIRE(_putenv_s("BRUTEFORCE_SURFACE_GUARD", report) == 0 &&
            _putenv_s("BRUTEFORCE_SURFACE_GUARD_EXCLUDE_PAGE", invalid ? "not-a-page" : page) == 0,
            "configure surface guard");
    if (invalid)
        return bruteforce_null_backend_install() == 0;
    REQUIRE(bruteforce_null_backend_install(), "install surface guard");
    surface(b, B_SIZE, 0);
    clear(0xF0, 0, 0);
    flip();
    REQUIRE(VirtualQuery(guest(b), &first, sizeof first) == sizeof first &&
            VirtualQuery(guest(b + 4096), &excluded, sizeof excluded) == sizeof excluded &&
            VirtualQuery(guest(b + 8192), &last, sizeof last) == sizeof last,
            "query guarded surface pages");
    REQUIRE((first.Protect & PAGE_NOACCESS) && !(excluded.Protect & PAGE_NOACCESS) &&
            (last.Protect & PAGE_NOACCESS), "exclude only the requested page");
    *(volatile uint32_t *)guest(b) = 0x12345678u;
    *(volatile uint32_t *)guest(b + 4096) = 0xABCDEF01u;
    Sleep(2100);
    flip();
    puts("surface guard exclusion passed");
    return 1;
}

static int scene(const char *out_path, int program, int gpu)
{
    uint32_t b = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t bz = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t a = xbox_ContiguousAlloc(A_SIZE * A_SIZE * 4, 4096);
    uint32_t tex = xbox_ContiguousAlloc(8 * 8 * 4, 4096);
    uint32_t p8 = xbox_ContiguousAlloc(8 * 8, 4096);
    uint32_t palette = xbox_ContiguousAlloc(256 * 4, 4096);
    uint32_t vb = xbox_ContiguousAlloc(0x1000, 4096);
    uint32_t report = xbox_ContiguousAlloc(0x1000, 4096);
    uint32_t *texels;
    unsigned i;
    FILE *f;

    REQUIRE(b && bz && a && tex && p8 && palette && vb && report, "allocate guest memory");
    texels = (uint32_t *)guest(tex);
    for (i = 0; i < 64; ++i)                         /* swizzled order: any pattern */
        texels[i] = (i & 1) ? 0xFFF08020u : (i & 2) ? 0xFF20C040u : 0xFF4060E0u;
    for (i = 0; i < 16; ++i)
        method_float(0x0680 + i * 4, i % 5 == 0 ? 1.0f : 0.0f);   /* composite = I */
    method(0x0314, 0);                               /* no lighting */
    if (program)
        load_program();

    /* Render to texture: A is red with a green triangle. */
    surface(a, A_SIZE, 0);
    clear(0xF0, 0xFFFF0000u, 0);
    combiners(0);
    {
        static const Pos p[3] = {{2, 2, 0, 1}, {30, 4, 0, 1}, {6, 28, 0, 1}};
        static const uint32_t c[3] = {0xFF00FF00u, 0xFF00FF00u, 0xFF00C000u};
        static const float uv[3][2] = {{0, 0}, {0, 0}, {0, 0}};
        draw(5, p, c, uv, 3, vb);
    }

    /* B: cleared, depth on. */
    surface(b, B_SIZE, bz);
    clear(0xF3, 0xFF102040u, 0xFFFFFF00u);
    method(0x030C, 1);                               /* depth test */
    method(0x0354, 0x201);                           /* LESS */
    method(0x035C, 1);                               /* depth write */

    /* A textured quad with interpolated colours, counted by a visibility
     * test: 36 x 36 pixels pass the depth test. */
    texture_swizzled8(tex);
    combiners(1);
    method(0x17C8, 0);                               /* CLEAR_REPORT_VALUE */
    method(0x17CC, 1);                               /* count */
    {
        static const Pos p[4] = {{4, 4, 1000, 1}, {40, 4, 1000, 1}, {40, 40, 1000, 1},
                                 {4, 40, 1000, 1}};
        static const uint32_t c[4] = {0xFFFFFFFFu, 0xFFFF8080u, 0xFF80FF80u, 0xFF8080FFu};
        static const float uv[4][2] = {{0.03f, 0.03f}, {2.03f, 0.03f}, {2.03f, 2.03f},
                                       {0.03f, 2.03f}};
        draw(8, p, c, uv, 4, vb);
    }
    method(0x17CC, 0);
    ((uint32_t *)guest(report))[3] = 0xFFFFFFFFu;    /* incomplete, as D3D leaves it */
    method(0x17D0, report - XBOX_CONTIG_BASE);       /* GET_REPORT */
    for (i = 0; i < 100000 && ((volatile uint32_t *)guest(report))[3] != 0; ++i) {
        nv2a_pb_exec_poll();                         /* asynchronous reports */
        Sleep(0);
    }
    printf("zpass %u\n", ((uint32_t *)guest(report))[2]);
    REQUIRE(((volatile uint32_t *)guest(report))[3] == 0, "visibility report completed");

    /* Queue reports across active counting, clears, empty intervals, and more
     * intervals than the query pool can hold without waiting. */
    {
        static const Pos p[4] = {{40, 40, 0, 1}, {44, 40, 0, 1},
                                 {44, 44, 0, 1}, {40, 44, 0, 1}};
        static const uint32_t c[4] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
        static const float uv[4][2] = {{0, 0}, {0, 0}, {0, 0}, {0, 0}};
        static const uint32_t cpu_counts[6] = {20, 40, 20, 20, 0, 1400};
        static const uint32_t gpu_counts[6] = {16, 32, 16, 16, 0, 1120};
        const uint32_t *expected = gpu ? gpu_counts : cpu_counts;
        unsigned j;
        int complete;
        method(0x030C, 0);
        combiners(0);
        method(0x17C8, 0);
        method(0x17CC, 1);
        draw(8, p, c, uv, 4, vb);
        if (gpu) {
            clear_rect(8, 8, 15, 15);
            clear(2, 0, 0x5A);
            clear_rect(0, 0, 63, 63);
            clear(2, 0, 0x11);
        }
        report_at(report, 1);
        draw(8, p, c, uv, 4, vb);
        report_at(report, 2);
        method(0x17C8, 0);
        if (gpu) {
            clear_rect(8, 8, 15, 15);
            clear(2, 0, 0xA5);
            clear_rect(0, 0, 63, 63);
        }
        draw(8, p, c, uv, 4, vb);
        method(0x17CC, 0);
        report_at(report, 3);
        report_at(report, 4);
        method(0x17C8, 0);
        report_at(report, 5);
        method(0x17C8, 0);
        for (j = 0; j < 70; ++j) {
            method(0x17CC, 1);
            draw(8, p, c, uv, 4, vb);
            if (gpu && j == 63) {
                clear_rect(8, 8, 15, 15);
                clear(2, 0, 0x33);
                clear_rect(0, 0, 63, 63);
            }
            method(0x17CC, 0);
        }
        report_at(report, 6);
        for (i = 0; i < 100000; ++i) {
            complete = 1;
            nv2a_pb_exec_poll();
            for (j = 1; j <= 6; ++j)
                if (((volatile uint32_t *)guest(report + j * 16))[3] != 0)
                    complete = 0;
            if (complete)
                break;
            Sleep(0);
        }
        REQUIRE(i < 100000, "queued visibility reports completed");
        for (j = 1; j <= 6; ++j) {
            uint32_t *r = (uint32_t *)guest(report + j * 16);
            if (r[2] != expected[j - 1]) {
                fprintf(stderr, "FAIL: visibility report %u: expected %u, got %u\n",
                        j, expected[j - 1], r[2]);
                return 0;
            }
            if (j > 1)
                REQUIRE(*(uint64_t *)guest(report + (j - 1) * 16) < *(uint64_t *)r,
                        "visibility timestamps stay ordered");
        }
        printf("visibility %u %u %u %u %u %u\n", expected[0], expected[1], expected[2],
               expected[3], expected[4], expected[5]);
        method(0x030C, 1);
    }

    /* A blended, nearer triangle partly over it. */
    method(0x0304, 1);                               /* blend */
    method(0x0344, 0x302);                           /* SRC_ALPHA */
    method(0x0348, 0x303);                           /* ONE_MINUS_SRC_ALPHA */
    method(0x0350, 0x8006);                          /* ADD */
    combiners(0);
    {
        static const Pos p[3] = {{20, 20, 500, 1}, {62, 24, 500, 1}, {24, 62, 500, 1}};
        static const uint32_t c[3] = {0x80FFFF00u, 0x80FFFF00u, 0x8000FFFFu};
        static const float uv[3][2] = {{0, 0}, {0, 0}, {0, 0}};
        draw(5, p, c, uv, 3, vb);
    }
    method(0x0304, 0);

    /* A, the render target, sampled in B's bottom-left corner. */
    texture_linear(a, A_SIZE);
    combiners(1);
    {
        static const Pos p[4] = {{2, 42, 100, 1}, {22, 42, 100, 1}, {22, 62, 100, 1},
                                 {2, 62, 100, 1}};
        static const uint32_t c[4] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
        static const float uv[4][2] = {{0.03f, 0.03f}, {32.03f, 0.03f},
                                       {32.03f, 32.03f}, {0.03f, 32.03f}};
        draw(8, p, c, uv, 4, vb);
    }
    flip();

    /* The texture rewritten at the same address, then drawn again. */
    surface(b, B_SIZE, bz);
    for (i = 0; i < 64; ++i)
        texels[i] = (i & 4) ? 0xFFFFFFFFu : 0xFF000000u;
    texture_swizzled8(tex);
    combiners(1);
    method(0x0354, 0x207);                           /* ALWAYS */
    {
        static const Pos p[4] = {{44, 2, 10, 1}, {62, 2, 10, 1}, {62, 20, 10, 1},
                                 {44, 20, 10, 1}};
        static const uint32_t c[4] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
        static const float uv[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
        draw(8, p, c, uv, 4, vb);
    }

    /* A palette rewrite at the same address in the same frame must invalidate
     * the cached P8 texture. */
    memset(guest(p8), 0, 64);
    memset(guest(palette), 0, 256 * 4);
    ((uint32_t *)guest(palette))[0] = 0xFFFF0000u;
    texture_palette8(p8, palette);
    combiners(1);
    {
        static const Pos left[4] = {{44, 22, 1, 1}, {52, 22, 1, 1},
                                    {52, 30, 1, 1}, {44, 30, 1, 1}};
        static const Pos right[4] = {{54, 22, 1, 1}, {62, 22, 1, 1},
                                     {62, 30, 1, 1}, {54, 30, 1, 1}};
        static const uint32_t c[4] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
        static const float uv[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
        draw(8, left, c, uv, 4, vb);
        ((uint32_t *)guest(palette))[0] = 0xFF00FF00u;
        draw(8, right, c, uv, 4, vb);
    }
    flip();

    f = fopen(out_path, "wb");
    REQUIRE(f != NULL, "open output");
    REQUIRE(fwrite(guest(b), 4, B_SIZE * B_SIZE, f) == B_SIZE * B_SIZE && fclose(f) == 0,
            "write output");
    return 1;
}

static int scene_cpu_frame(const char *out_path, int overlay)
{
    static const Pos quad[4] = {{20, 20, 1, 1}, {44, 20, 1, 1},
                                {44, 44, 1, 1}, {20, 44, 1, 1}};
    static const uint32_t red[4] = {
        0xFFFF2020u, 0xFFFF2020u, 0xFFFF2020u, 0xFFFF2020u
    };
    static const float uv[4][2] = {{0, 0}, {0, 0}, {0, 0}, {0, 0}};
    uint32_t b = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t vb = xbox_ContiguousAlloc(0x1000, 4096);
    uint32_t *pixels;
    unsigned x, y;
    FILE *f;

    REQUIRE(b && vb, "allocate CPU framebuffer fixture");
    identity_matrix();
    surface(b, B_SIZE, 0);
    clear(0xF0, 0xFF000000u, 0);
    pixels = (uint32_t *)guest(b);
    for (y = 0; y < B_SIZE; ++y)
        for (x = 0; x < B_SIZE; ++x)
            pixels[y * B_SIZE + x] = x < B_SIZE / 2 ? 0xFFC04020u : 0xFF40C020u;
    if (overlay) {
        combiners(0);
        draw(8, quad, red, uv, 4, vb);
    }
    flip();
    f = fopen(out_path, "wb");
    REQUIRE(f != NULL, "open CPU framebuffer output");
    REQUIRE(fwrite(guest(b), 4, B_SIZE * B_SIZE, f) == B_SIZE * B_SIZE &&
            fclose(f) == 0, "write CPU framebuffer output");
    puts("CPU framebuffer frames 1");
    return 1;
}

static void fill_bc(uint32_t va, uint32_t format, uint16_t color)
{
    unsigned block_size = format == 0x0C ? 8 : 16;
    uint8_t *base = (uint8_t *)guest(va);
    unsigned i;
    for (i = 0; i < 16; ++i) {
        uint8_t *block = base + i * block_size;
        uint8_t *rgb = block + (block_size == 8 ? 0 : 8);
        memset(block, 0, block_size);
        if (format == 0x0E)
            memset(block, 0xAA, 8);
        else if (format == 0x0F)
            block[0] = block[1] = 0x80;
        memcpy(rgb, &color, sizeof color);
        memcpy(rgb + 2, &color, sizeof color);
    }
}

static void texture_bc(uint32_t va, uint32_t format, int cube)
{
    method(0x1B00, va - XBOX_CONTIG_BASE);
    method(0x1B10, 512u << 16);                     /* stale linear pitch */
    method(0x1B04, 2u << 4 | format << 8 | (cube ? 5u : 1u) << 16
                    | 4u << 20 | 4u << 24 | (cube ? 1u << 2 : 0));
    method(0x1B08, 3u | 3u << 8);
    method(0x1B14, 1u << 24 | 1u << 16);
}

static int scene_bc(const char *out_path)
{
    static const uint32_t formats[3] = {0x0C, 0x0E, 0x0F};
    static const uint16_t colors[6] = {0xF800, 0x07E0, 0x001F, 0xFFE0, 0xF81F, 0x07FF};
    static const float directions[6][3] = {
        {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}
    };
    static const uint32_t white[4] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    static const float uv[4][2] = {{0.03f, 0.03f}, {0.97f, 0.03f},
                                   {0.97f, 0.97f}, {0.03f, 0.97f}};
    uint32_t b = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t source[3];
    uint32_t vb = xbox_ContiguousAlloc(0x1000, 4096);
    unsigned i, face, vertex, component;
    FILE *f;

    REQUIRE(b && vb, "allocate BC fixture output");
    for (i = 0; i < 3; ++i) {
        uint32_t stride = formats[i] == 0x0C ? 256 : 384;
        source[i] = xbox_ContiguousAlloc(0x1000, 4096);
        REQUIRE(source[i], "allocate BC fixture texture");
        memset(guest(source[i]), 0, 0x1000);
        fill_bc(source[i], formats[i], 0xFFFF);
        for (face = 0; face < 6; ++face)
            fill_bc(source[i] + 0x200 + face * stride, formats[i], colors[face]);
    }
    for (i = 0; i < 16; ++i)
        method_float(0x0680 + i * 4, i % 5 == 0 ? 1.0f : 0.0f);
    method(0x0314, 0);
    surface(b, B_SIZE, 0);
    clear(0xF0, 0xFF102040u, 0);
    for (i = 0; i < 3; ++i) {
        float y = (float)(2 + i * 12);
        Pos p[4] = {{1, y, 0, 1}, {8, y, 0, 1}, {8, y + 7, 0, 1}, {1, y + 7, 0, 1}};
        texture_bc(source[i], formats[i], 0);
        combiners(1);
        draw(8, p, white, uv, 4, vb);
        texture_bc(source[i] + 0x200, formats[i], 1);
        method(0x1E70, 3);                          /* CUBEMAP */
        for (face = 0; face < 6; ++face) {
            float direction[4][3];
            float x = (float)(10 + face * 9);
            p[0].x = p[3].x = x;
            p[1].x = p[2].x = x + 7;
            for (vertex = 0; vertex < 4; ++vertex)
                for (component = 0; component < 3; ++component)
                    direction[vertex][component] = directions[face][component];
            draw_with_texcoords(8, p, white, &direction[0][0], 3, 4, vb);
        }
    }
    flip();
    f = fopen(out_path, "wb");
    REQUIRE(f != NULL, "open BC output");
    REQUIRE(fwrite(guest(b), 4, B_SIZE * B_SIZE, f) == B_SIZE * B_SIZE && fclose(f) == 0,
            "write BC output");
    puts("BC scene drawn");
    return 1;
}

static void mip_quad(float x, float y, float u, uint32_t vb)
{
    const Pos p[4] = {{x, y, 0, 1}, {x + 4, y, 0, 1},
                      {x + 4, y + 4, 0, 1}, {x, y + 4, 0, 1}};
    const float uv[4][2] = {{u, 0}, {u + 1, 0}, {u + 1, 1}, {u, 1}};
    static const uint32_t white[4] = {
        0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu
    };
    draw(8, p, white, uv, 4, vb);
}

static int scene_mipmaps(const char *out_path)
{
    static const uint32_t colors[] = {
        0xFFFF0000u, 0xFF00FF00u, 0xFF0000FFu, 0xFFFFFF00u, 0xFFFF00FFu
    };
    static const unsigned texels[] = {256, 64, 16, 4, 1};
    uint32_t b = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t tex = xbox_ContiguousAlloc(0x1000, 4096);
    uint32_t vb = xbox_ContiguousAlloc(0x1000, 4096);
    uint32_t target = xbox_ContiguousAlloc(16 * 16 * 4, 4096);
    uint32_t *pixels;
    unsigned level, i, offset = 0;
    FILE *f;
    REQUIRE(b && tex && vb && target, "allocate mipmap scene");
    pixels = (uint32_t *)guest(tex);
    for (level = 0; level < 5; ++level)
        for (i = 0; i < texels[level]; ++i)
            pixels[offset++] = colors[level];
    identity_matrix();
    surface(b, B_SIZE, 0);
    clear(0xF0, 0xFF000000u, 0);
    method(0x1B00, tex - XBOX_CONTIG_BASE);
    method(0x1B04, 2u << 4 | 0x06u << 8 | 5u << 16 | 4u << 20 | 4u << 24);
    method(0x1B08, 3u | 3u << 8);
    method(0x1B0C, 0x40000000u | 0xFFFu << 6);
    combiners(1);

    method(0x1B14, 1u << 24 | 3u << 16);
    mip_quad(2, 2, 0, vb);                        /* level 2 */
    method(0x1B14, 1u << 24 | 1u << 16);
    mip_quad(9, 2, 0, vb);                        /* no mip filter */
    method(0x1B14, 1u << 24 | 3u << 16);
    method(0x1B0C, 0x40000000u | 0x100u << 6);
    mip_quad(16, 2, 0, vb);                       /* max LOD 1 */
    method(0x1B0C, 0x40000000u | 0x300u << 18 | 0xFFFu << 6);
    mip_quad(23, 2, 0, vb);                       /* min LOD 3 */
    method(0x1B0C, 0x40000000u | 0xFFFu << 6);
    method(0x1B14, 1u << 24 | 3u << 16 | 0x100u);
    mip_quad(30, 2, 0, vb);                       /* bias +1 */
    method(0x1B14, 1u << 24 | 5u << 16 | 0x80u);
    mip_quad(37, 2, 0, vb);                       /* half-way between levels 2 and 3 */
    for (i = 0; i < 16; ++i)
        pixels[256 + 64 + i] = 0xFF00FFFFu;
    method(0x1B14, 1u << 24 | 3u << 16);
    mip_quad(44, 2, 0, vb);                       /* same-frame level 2 rewrite */
    method(0x1B04, 2u << 4 | 0x06u << 8 | 2u << 16 | 4u << 20 | 4u << 24);
    mip_quad(51, 2, 0, vb);                       /* only two declared levels */
    method(0x1B04, 2u << 4 | 0x06u << 8 | 5u << 16 | 4u << 20 | 4u << 24);
    method(0x1B14, 1u << 24 | 5u << 16);
    method(0x1B0C, 0x40000000u | 0x280u << 18 | 0x280u << 6);
    mip_quad(58, 2, 0, vb);                       /* fractional LOD 2.5 */
    method(0x1B0C, 0x40000000u | 0xFFFu << 6);
    method(0x1B14, 1u << 24 | 3u << 16 | 0x1F00u);
    mip_quad(2, 10, 0, vb);                       /* bias -1 */
    pixels[1] = 0xFF00FF00u;
    method(0x1B14, 1u << 24 | 6u << 16);
    sample_quad(2, 20, 0.0625f, 0.03125f, vb);   /* magnification point */
    method(0x1B14, 2u << 24 | 1u << 16);
    sample_quad(14, 20, 0.0625f, 0.03125f, vb);  /* magnification linear */
    pixels[256 + 64 + 1] = 0xFFFFFF00u;
    method(0x1B14, 2u << 24 | 3u << 16);
    mip_quad(30, 20, 0.125f, vb);                 /* minification point */
    method(0x1B14, 1u << 24 | 4u << 16);
    mip_quad(37, 20, 0.125f, vb);                 /* minification linear */
    method(0x1B40, tex - XBOX_CONTIG_BASE);
    method(0x1B44, 2u << 4 | 0x06u << 8 | 5u << 16 | 4u << 20 | 4u << 24);
    method(0x1B48, 3u | 3u << 8);
    method(0x1B4C, 0x40000000u | 0x100u << 6);
    method(0x1B54, 1u << 24 | 3u << 16);
    method(0x1748, vb + 0x800 - XBOX_CONTIG_BASE);
    method(0x1788, 0x0822);                       /* float2 stage-1 coordinates */
    combiners_stage(1);
    mip_quad(2, 34, 0, vb);                       /* stage-1 max LOD 1 */
    method(0x1B4C, 0x40000000u | 0x300u << 18 | 0x300u << 6);
    mip_quad(9, 34, 0, vb);                       /* stage-1 LOD 3 */
    surface(target, 16, 0);
    clear(0xF0, 0xFF9933CCu, 0);
    surface(b, B_SIZE, 0);
    method(0x1B00, target - XBOX_CONTIG_BASE);
    method(0x1B14, 1u << 24 | 3u << 16);
    combiners(1);
    mip_quad(16, 34, 0, vb);                      /* render target remains level zero */
    flip();
    f = fopen(out_path, "wb");
    REQUIRE(f && fwrite(guest(b), 4, B_SIZE * B_SIZE, f) == B_SIZE * B_SIZE &&
            fclose(f) == 0, "write mipmap scene");
    puts("mipmap scene drawn");
    return 1;
}

static int scene_mip_cube(const char *out_path)
{
    static const float direction[6][3] = {
        {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}
    };
    static const uint32_t base[6] = {
        0xFFFF0000u, 0xFF00FF00u, 0xFF0000FFu,
        0xFFFFFF00u, 0xFFFF00FFu, 0xFF00FFFFu
    };
    static const uint32_t white[4] = {
        0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu
    };
    Nv2aTexture t = {0};
    GpuTextureLayout layout;
    uint32_t b = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t tex = xbox_ContiguousAlloc(0x3000, 4096);
    uint32_t vb = xbox_ContiguousAlloc(0x1000, 4096);
    unsigned face, level, i;
    FILE *f;
    REQUIRE(b && tex && vb, "allocate mipmap cube scene");
    t.width = t.height = 16;
    t.color = 0x06;
    t.levels = 5;
    REQUIRE(gpu_texture_layout(&t, 6, 1, &layout) && layout.faces == 6 &&
            layout.levels == 5, "cube scene layout");
    for (face = 0; face < 6; ++face)
        for (level = 0; level < 5; ++level) {
            const GpuTextureSubresource *s = &layout.subresource[face][level];
            uint32_t color = level == 0 ? base[face] :
                (0xFF000000u | ((face + 1) * 20u) << 16 |
                 ((face + 1) * 15u) << 8 | (160u + level * 10u));
            uint32_t *pixels = (uint32_t *)((uint8_t *)guest(tex) + s->offset);
            for (i = 0; i < s->width * s->height; ++i)
                pixels[i] = color;
        }
    identity_matrix();
    surface(b, B_SIZE, 0);
    clear(0xF0, 0xFF000000u, 0);
    method(0x1B00, tex - XBOX_CONTIG_BASE);
    method(0x1B04, 4u | 2u << 4 | 0x06u << 8 | 5u << 16 | 4u << 20 | 4u << 24);
    method(0x1B08, 3u | 3u << 8 | 3u << 16);
    method(0x1B0C, 0x40000000u | 0x200u << 18 | 0x200u << 6);
    method(0x1B14, 1u << 24 | 3u << 16);
    combiners(1);
    method(0x1E70, 3u);
    for (face = 0; face < 7; ++face) {
        float x = 2.0f + face * 8.0f;
        Pos p[4] = {{x, 10, 0, 1}, {x + 6, 10, 0, 1},
                    {x + 6, 16, 0, 1}, {x, 16, 0, 1}};
        float uv[4][3];
        unsigned selected = face < 6 ? face : 5;
        if (face == 6) {
            const GpuTextureSubresource *s = &layout.subresource[5][2];
            uint32_t *pixels = (uint32_t *)((uint8_t *)guest(tex) + s->offset);
            for (i = 0; i < s->width * s->height; ++i)
                pixels[i] = 0xFFFFFFFFu;
        }
        for (i = 0; i < 4; ++i)
            memcpy(uv[i], direction[selected], sizeof uv[i]);
        draw_with_texcoords(8, p, white, &uv[0][0], 3, 4, vb);
    }
    flip();
    f = fopen(out_path, "wb");
    REQUIRE(f && fwrite(guest(b), 4, B_SIZE * B_SIZE, f) == B_SIZE * B_SIZE &&
            fclose(f) == 0, "write mipmap cube scene");
    puts("mipmap cube scene drawn");
    return 1;
}

static int test_scale_config(void)
{
    static const char *const invalid_outputs[] = {
        "+1920x1080", "-1x1080", "4294969216x1080", "16385x1080",
        "0x1080", "1920x1080x", " 1920x1080", "1920x 1080", "1x16384",
        "100x100"
    };
    static const char *const invalid_scales[] = {"nan", "inf", "0.499", "10.01", "2x"};
    GpuScaleConfig config, invalid;
    GpuScaleUpdate update;
    uint32_t w, h;
    unsigned i;

    REQUIRE(_putenv_s("RECOMP_GPU_SCALE", "native") == 0, "set native scale");
    for (i = 0; i < sizeof invalid_outputs / sizeof invalid_outputs[0]; ++i) {
        REQUIRE(_putenv_s("RECOMP_GPU_OUTPUT", invalid_outputs[i]) == 0, "set invalid output");
        REQUIRE(!gpu_scale_prepare_config(&config), "reject malformed or unsupported output");
        REQUIRE(!gpu_scale_commit_config(&config), "reject an unsuccessful configuration plan");
        REQUIRE(!gpu_scale_requested() && gpu_scale_value() == 1.0f && gpu_scale_epoch() == 0,
                "invalid output leaves configuration uncommitted");
    }
    REQUIRE(_putenv_s("RECOMP_GPU_OUTPUT", "3840x2160") == 0 &&
            gpu_scale_prepare_config(&config), "prepare landscape output");
    REQUIRE(config.width == 2880 && config.height == 2160 && config.scale == 4.5f,
            "landscape output uses the 4:3 picture, not the client");
    REQUIRE(_putenv_s("RECOMP_GPU_OUTPUT", "1080x1920") == 0 &&
            gpu_scale_prepare_config(&config), "prepare portrait output");
    REQUIRE(config.width == 1080 && config.height == 810 && config.scale == 1.6875f,
            "portrait output uses its letterboxed picture height");
    REQUIRE(!gpu_scale_requested() && gpu_scale_value() == 1.0f,
            "preparing valid configuration does not commit it");
    REQUIRE(_putenv_s("RECOMP_GPU_SCALE", "1") == 0 &&
            !gpu_scale_prepare_config(&config), "reject output with numeric scale");
    REQUIRE(_putenv_s("RECOMP_GPU_OUTPUT", "") == 0, "clear fixed output");
    for (i = 0; i < sizeof invalid_scales / sizeof invalid_scales[0]; ++i) {
        REQUIRE(_putenv_s("RECOMP_GPU_SCALE", invalid_scales[i]) == 0, "set invalid scale");
        REQUIRE(!gpu_scale_prepare_config(&config), "reject invalid scale");
    }
    w = h = 123;
    REQUIRE(gpu_scale_surface_size_for(2.0f, 1280, 960, 2, 2, &w, &h) &&
            w == 1280 && h == 960, "scaled AA dimensions");
    w = h = 123;
    REQUIRE(!gpu_scale_surface_size_for(2.0f, 9000, 480, 1, 1, &w, &h) &&
            w == 123 && h == 123, "out-of-range surface leaves dimensions unchanged");
    REQUIRE(!gpu_scale_surface_size_for(1.0f, 16385, 480, 1, 1, &w, &h),
            "unscaled surface obeys D3D11 limits");
    REQUIRE(_putenv_s("RECOMP_GPU_SCALE", "native") == 0 &&
            _putenv_s("RECOMP_GPU_OUTPUT", "1080x1920") == 0 &&
            gpu_scale_prepare_config(&config), "prepare fixed native output");
    invalid = config;
    invalid.scale = 4.5f;
    REQUIRE(!gpu_scale_commit_config(&invalid) && !gpu_scale_requested(),
            "reject a mutated configuration plan");
    REQUIRE(gpu_scale_commit_config(&config), "commit fixed native output");
    REQUIRE(gpu_scale_fixed_output(&w, &h) && w == 1080 && h == 810,
            "fixed picture committed");
    REQUIRE(gpu_scale_prepare_output(1920, 1080, &update) && !update.changed &&
            gpu_scale_commit_output(&update) && gpu_scale_value() == 1.6875f,
            "live output cannot override fixed native output");
    puts("scale configuration verified");
    return 1;
}

static int test_scale_stale_update(void)
{
    GpuScaleConfig config;
    GpuScaleUpdate first, stale, invalid;
    uint32_t w, h;
    REQUIRE(_putenv_s("RECOMP_GPU_SCALE", "native") == 0 &&
            _putenv_s("RECOMP_GPU_OUTPUT", "") == 0 &&
            gpu_scale_prepare_config(&config) && gpu_scale_commit_config(&config),
            "commit live native configuration");
    REQUIRE(gpu_scale_prepare_output(640, 480, &first) &&
            gpu_scale_prepare_output(1280, 960, &stale), "prepare competing output updates");
    REQUIRE(gpu_scale_value() == 2.0f && gpu_scale_epoch() == 0,
            "prepared output leaves state unchanged");
    invalid = first;
    invalid.scale = 9.0f;
    REQUIRE(!gpu_scale_commit_output(&invalid) && gpu_scale_value() == 2.0f,
            "reject a mutated output plan");
    invalid = first;
    invalid.width = 0;
    REQUIRE(!gpu_scale_commit_output(&invalid) && gpu_scale_epoch() == 0,
            "reject invalid dimensions in an output plan");
    invalid = first;
    invalid.changed = 2;
    REQUIRE(!gpu_scale_commit_output(&invalid) && gpu_scale_epoch() == 0,
            "reject a non-boolean output change flag");
    REQUIRE(gpu_scale_commit_output(&first) && !gpu_scale_commit_output(&stale),
            "reject stale output update");
    REQUIRE(gpu_scale_value() == 1.0f && gpu_scale_epoch() == 1 &&
            gpu_scale_output_size(&w, &h) && w == 640 && h == 480,
            "stale update does not overwrite committed output");
    REQUIRE(gpu_scale_prepare_output(640, 480, &first) && !first.changed,
            "prepare an unchanged output plan");
    invalid = first;
    ++invalid.width;
    REQUIRE(!gpu_scale_commit_output(&invalid) && gpu_scale_output_size(&w, &h) &&
            w == 640 && h == 480, "reject a mutated unchanged-output plan");
    REQUIRE(gpu_scale_commit_output(&first), "accept an unchanged output plan");
    REQUIRE(!gpu_scale_prepare_output(320, 239, &first) &&
            gpu_scale_value() == 1.0f && gpu_scale_epoch() == 1,
            "unsupported live output leaves state unchanged");
    puts("stale scale update rejected");
    return 1;
}

static int scale_init_on_worker(void)
{
    REQUIRE(!bruteforce_d3d11_test_initialize_device(),
            "resolve allocation failure rejects device initialization");
    REQUIRE(!gpu_scale_requested() && gpu_scale_value() == 1.0f && gpu_scale_epoch() == 0 &&
            bruteforce_d3d11_test_device_thread() == 0,
            "failed initialization leaves scale and device owner uncommitted");
    REQUIRE(bruteforce_d3d11_test_initialize_device(), "retry initialization");
    REQUIRE(gpu_scale_requested() && gpu_scale_value() == 2.0f &&
            bruteforce_d3d11_test_device_thread() == GetCurrentThreadId(),
            "retry commits the prepared scale on the GPU owner thread");
    return 1;
}

static DWORD WINAPI scale_init_worker(void *unused)
{
    (void)unused;
    return scale_init_on_worker() ? 0 : 1;
}

static int test_scale_init_retry(const char *mode)
{
    const char *stage = mode + strlen("scale-init-retry-");
    HANDLE worker;
    DWORD result;
    REQUIRE(_putenv_s("RECOMP_D3D11_WARP", "1") == 0 &&
            _putenv_s("RECOMP_GPU_SCALE", "2") == 0, "set initial scale");
    REQUIRE(bruteforce_d3d11_install() && !gpu_scale_requested() &&
            gpu_scale_value() == 1.0f && bruteforce_d3d11_test_device_thread() == 0,
            "installation prepares scale without creating a device on the installer thread");
    REQUIRE(_putenv_s("RECOMP_GPU_SCALE", "1.5") == 0,
            "change the environment after preparing the configuration");
    if (strcmp(stage, "preflight") == 0)
        bruteforce_d3d11_test_fail("resolve-init", 1);
    else
        gpu_scale_test_fail_init(stage);
    worker = CreateThread(NULL, 0, scale_init_worker, NULL, 0, NULL);
    REQUIRE(worker != NULL, "start synthetic GPU owner thread");
    REQUIRE(WaitForSingleObject(worker, 30000) == WAIT_OBJECT_0 &&
            GetExitCodeThread(worker, &result) && result == 0,
            "GPU owner thread initializes and retries");
    CloseHandle(worker);
    puts("scale initialization retried");
    return 1;
}

typedef struct ScaleFixture {
    uint32_t a, b, az, bz, vb, report;
} ScaleFixture;

static int prepare_scale_fixture(ScaleFixture *f)
{
    memset(f, 0, sizeof *f);
    f->a = xbox_ContiguousAlloc(64 * 64 * 4, 4096);
    f->b = xbox_ContiguousAlloc(64 * 64 * 4, 4096);
    f->az = xbox_ContiguousAlloc(64 * 64 * 4, 4096);
    f->bz = xbox_ContiguousAlloc(64 * 64 * 4, 4096);
    f->vb = xbox_ContiguousAlloc(0x1000, 4096);
    f->report = xbox_ContiguousAlloc(0x1000, 4096);
    REQUIRE(f->a && f->b && f->az && f->bz && f->vb && f->report,
            "allocate scale fixture guest surfaces");
    identity_matrix();
    surface(f->a, 64, f->az);
    clear(0xF3, 0xFFFF0000u, 0xFFFFFF00u);
    surface(f->b, 32, f->bz);
    clear(0xF3, 0xFF00FF00u, 0xFFFFFF00u);
    REQUIRE(bruteforce_d3d11_test_native_output(640, 480, f->a, 1),
            "establish native scale-one resources");
    surface(f->a, 64, f->az);
    clear(0xF3, 0xFFFF0000u, 0xFFFFFF00u);
    surface(f->b, 32, f->bz);
    clear(0xF3, 0xFF00FF00u, 0xFFFFFF00u);
    return 1;
}

static int fsr1_selected(void)
{
    const char *filter = getenv("RECOMP_GPU_UPSCALE");
    return filter && _stricmp(filter, "fsr1") == 0;
}

static int test_scale_transaction(const char *mode)
{
    ScaleFixture f;
    BruteforceD3D11TestSnapshot a, b, after_a, after_b;
    const char *stage = strstr(mode, "scale-txn-") + strlen("scale-txn-");
    unsigned occurrence = 1;
    int busy = strcmp(stage, "busy") == 0;
    int fsr = fsr1_selected();

    REQUIRE(prepare_scale_fixture(&f), "prepare transaction fixture");
    REQUIRE(bruteforce_d3d11_test_snapshot(f.a, f.az, &a) &&
            bruteforce_d3d11_test_snapshot(f.b, f.bz, &b),
            "capture original scale resources");
    REQUIRE(a.scale == 1.0f && a.epoch == 1 && a.color_width == 64 &&
            a.depth_width == 64 && b.color_width == 32 && b.depth_width == 32 &&
            a.shared && a.shared_width == 640 && a.shared_height == 480 &&
            !a.resolve && a.staging, "baseline contains all expected resources");
    REQUIRE(fsr ? a.shared_fsr && a.shared_fsr_rtv && a.shared_fsr_srv
                : !a.shared_fsr && !a.shared_fsr_rtv && !a.shared_fsr_srv,
            "the FSR 1 intermediate exists with the shared frame only when selected");
    if (busy) {
        REQUIRE(bruteforce_d3d11_test_shared_busy(1), "make shared frame consumer-owned");
    } else {
        if (strcmp(stage, "color-second") == 0) {
            stage = "color-texture";
            occurrence = 2;
        } else if (strcmp(stage, "migration-second") == 0) {
            stage = "color-migrate";
            occurrence = 2;
        }
        bruteforce_d3d11_test_fail(stage, occurrence);
    }
    REQUIRE(!bruteforce_d3d11_test_native_output(1280, 960, f.b, 1),
            "failed allocation or busy consumer rejects entire update");
    REQUIRE(bruteforce_d3d11_test_snapshot(f.a, f.az, &after_a) &&
            bruteforce_d3d11_test_snapshot(f.b, f.bz, &after_b) &&
            memcmp(&a, &after_a, sizeof a) == 0 && memcmp(&b, &after_b, sizeof b) == 0,
            "failure retains scale, bindings, color, depth, shared and readback resources");
    if (busy)
        REQUIRE(bruteforce_d3d11_test_shared_busy(0), "complete the real keyed-mutex handoff");
    REQUIRE(bruteforce_d3d11_test_readback(f.a) &&
            ((uint32_t *)guest(f.a))[0] == 0xFFFF0000u,
            "retained color remains usable after rollback");
    REQUIRE(bruteforce_d3d11_test_native_output(1280, 960, f.b, 1),
            "retry commits all resources");
    REQUIRE(bruteforce_d3d11_test_snapshot(f.a, f.az, &after_a) &&
            bruteforce_d3d11_test_snapshot(f.b, f.bz, &after_b),
            "capture committed resources");
    REQUIRE(after_a.scale == 2.0f && after_a.epoch == 2 &&
            after_a.color != a.color && after_b.color != b.color &&
            after_a.depth != a.depth && after_b.depth != b.depth &&
            after_a.color_width == 128 && after_a.depth_width == 128 &&
            after_b.color_width == 64 && after_b.depth_width == 64 &&
            after_a.shared != a.shared && after_a.shared_width == 1280 &&
            after_a.shared_height == 960 && after_a.resolve &&
            after_a.staging != a.staging,
            "retry commits every replacement and the new epoch together");
    REQUIRE(fsr ? after_a.shared_fsr && after_a.shared_fsr != a.shared_fsr &&
                  after_a.shared_fsr_srv != a.shared_fsr_srv
                : !after_a.shared_fsr,
            "the FSR 1 intermediate is replaced with the shared frame");
    REQUIRE(bruteforce_d3d11_test_readback(f.a) &&
            ((uint32_t *)guest(f.a))[0] == 0xFFFF0000u &&
            bruteforce_d3d11_test_readback(f.b) &&
            ((uint32_t *)guest(f.b))[0] == 0xFF00FF00u,
            "GPU-authoritative colors survive successful migration");
    puts("scale transaction rolled back and retried");
    return 1;
}

static int test_scale_small_change(void)
{
    ScaleFixture f;
    BruteforceD3D11TestSnapshot original, after;
    uint32_t w, h;

    REQUIRE(prepare_scale_fixture(&f) &&
            bruteforce_d3d11_test_snapshot(f.a, f.az, &original),
            "prepare small native resize");
    bruteforce_d3d11_test_fail("shared-texture", 1);
    REQUIRE(!bruteforce_d3d11_test_native_output(641, 480, f.a, 1) &&
            bruteforce_d3d11_test_snapshot(f.a, f.az, &after) &&
            memcmp(&original, &after, sizeof original) == 0 &&
            gpu_scale_output_size(&w, &h) && w == 640 && h == 480,
            "failed output-only resize keeps prior output and resources");
    REQUIRE(bruteforce_d3d11_test_native_output(641, 480, f.a, 1) &&
            bruteforce_d3d11_test_snapshot(f.a, f.az, &after),
            "commit output-only resize");
    REQUIRE(after.epoch == original.epoch && after.scale == 1.0f &&
            after.color == original.color && after.depth == original.depth &&
            after.shared != original.shared && after.shared_width == 641 &&
            gpu_scale_output_size(&w, &h) && w == 641 && h == 480,
            "output-only resize retains scale resources and epoch");
    original = after;
    REQUIRE(bruteforce_d3d11_test_native_output(641, 481, f.a, 1) &&
            bruteforce_d3d11_test_snapshot(f.a, f.az, &after),
            "commit scale change rounded to the same surface dimensions");
    REQUIRE(after.epoch == original.epoch + 1 &&
            fabsf(after.scale - 481.0f / 480.0f) < 0.00001f &&
            after.color == original.color && after.depth == original.depth &&
            after.shared != original.shared && after.shared_height == 481,
            "unchanged physical sizes retain color and depth across an epoch");
    original = after;
    REQUIRE(!bruteforce_d3d11_test_native_output(320, 239, f.a, 1) &&
            !bruteforce_d3d11_test_native_output(16385, 480, f.a, 1) &&
            bruteforce_d3d11_test_snapshot(f.a, f.az, &after) &&
            memcmp(&original, &after, sizeof original) == 0,
            "invalid live pictures leave the committed resources untouched");
    puts("small native changes verified");
    return 1;
}

static int consume_scale_window_frame(uint32_t color)
{
    GpuPresentTrace trace;
    gpu_present_frame_capture((const uint32_t *)guest(color), 1,
                              xbox_FramebufferWindowNextFrameId(), &trace);
    REQUIRE(trace.route == GPU_PRESENT_SHARED_REJECTED && trace.shared_release == S_OK,
            "presenter acquires and releases the matching shared frame");
    return 1;
}

static int test_scale_window(void)
{
    BruteforceD3D11TestSnapshot before, after;
    uint32_t color = xbox_ContiguousAlloc(64 * 64 * 4, 4096);
    uint32_t depth = xbox_ContiguousAlloc(64 * 64 * 4, 4096);
    HWND window;

    REQUIRE(color && depth && _putenv_s("RECOMP_PRESENT_VSYNC", "0") == 0,
            "prepare window fixture");
    window = CreateWindowExA(0, "STATIC", "scale fixture", WS_POPUP,
                             0, 0, 800, 600, NULL, NULL, GetModuleHandleA(NULL), NULL);
    REQUIRE(window != NULL && gpu_present_init(window, 64, 64),
            "initialize synthetic hidden D3D11 presenter");
    surface(color, 64, depth);
    clear(0xF3, 0xFF336699u, 0xFFFFFF00u);
    REQUIRE(bruteforce_d3d11_test_readback(color) &&
            bruteforce_d3d11_test_snapshot(color, depth, &before) &&
            before.scale == 1.25f && before.epoch == 1 &&
            before.color_width == 80 && before.shared_width == 800 &&
            before.shared_height == 600, "live wide window commits its 4:3 picture");
    REQUIRE(!fsr1_selected() || before.shared_fsr,
            "the FSR 1 intermediate is committed with the live picture");
    REQUIRE(SetWindowPos(window, NULL, 0, 0, 600, 800,
                         SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE),
            "resize to portrait client");
    REQUIRE(bruteforce_d3d11_test_readback(color) &&
            bruteforce_d3d11_test_snapshot(color, depth, &after) &&
            memcmp(&before, &after, sizeof before) == 0,
            "a pending presenter frame defers the live resize");
    REQUIRE(consume_scale_window_frame(color), "consume the pending shared frame");
    bruteforce_d3d11_test_fail("color-rtv", 1);
    REQUIRE(bruteforce_d3d11_test_readback(color) &&
            bruteforce_d3d11_test_snapshot(color, depth, &after) &&
            memcmp(&before, &after, sizeof before) == 0,
            "failed live resize keeps old output and all resources");
    REQUIRE(consume_scale_window_frame(color), "old output remains publishable after failure");
    REQUIRE(bruteforce_d3d11_test_readback(color) &&
            bruteforce_d3d11_test_snapshot(color, depth, &after) &&
            after.scale == 0.9375f && after.epoch == 2 &&
            after.color_width == 60 && after.shared_width == 600 &&
            after.shared_height == 450 && after.shared != before.shared,
            "retry uses the portrait window's letterboxed 600x450 picture");
    REQUIRE(consume_scale_window_frame(color), "consume resized shared frame");
    gpu_present_shutdown();
    DestroyWindow(window);
    puts("live native window resize verified");
    return 1;
}

/* An upscaled publish that fails mid-resolve must hand the presenter nothing:
 * the producer keeps key 0, no frame is submitted, and the CPU picture is
 * presented from then on. The fsr1-* stages fail inside the FSR pass itself:
 * before EASU, and between EASU and RCAS with the intermediate half written. */
static int test_scale_publish_failure(const char *mode)
{
    const char *stage = strstr(mode, "scale-publish-") + strlen("scale-publish-");
    int fsr = fsr1_selected();
    uint32_t color = xbox_ContiguousAlloc(64 * 64 * 4, 4096);
    uint32_t depth = xbox_ContiguousAlloc(64 * 64 * 4, 4096);
    BruteforceD3D11TestSnapshot snapshot;
    BruteforceD3D11PipelineStats start, published, failed, later;
    GpuPresentTrace trace;
    HWND window;

    REQUIRE(color && depth && _putenv_s("RECOMP_PRESENT_VSYNC", "0") == 0,
            "prepare publish failure fixture");
    REQUIRE(strcmp(stage, "shared-resolve") == 0 ||
            (fsr && (strcmp(stage, "fsr1-easu-constants") == 0 ||
                     strcmp(stage, "fsr1-rcas-constants") == 0)),
            "known publish failure stage; fsr1-* stages need RECOMP_GPU_UPSCALE=fsr1");
    window = CreateWindowExA(0, "STATIC", "publish failure fixture", WS_POPUP,
                             0, 0, 800, 600, NULL, NULL, GetModuleHandleA(NULL), NULL);
    REQUIRE(window != NULL && gpu_present_init(window, 64, 64),
            "initialize synthetic hidden D3D11 presenter");
    surface(color, 64, depth);
    clear(0xF3, 0xFF336699u, 0xFFFFFF00u);
    REQUIRE(bruteforce_d3d11_test_pipeline(color, depth, &start), "capture publish baseline");
    REQUIRE(bruteforce_d3d11_test_readback(color) &&
            bruteforce_d3d11_test_snapshot(color, depth, &snapshot) &&
            snapshot.scale == 1.25f && snapshot.color_width == 80 &&
            snapshot.shared_width == 800 && snapshot.shared_height == 600 &&
            (fsr ? snapshot.shared_fsr != 0 : snapshot.shared_fsr == 0),
            "the 80x80 picture is upscaled into the 800x600 shared frame");
    REQUIRE(bruteforce_d3d11_test_pipeline(color, depth, &published) &&
            published.present_shared == start.present_shared + 1 &&
            !published.present_failed, "the first upscaled frame is published");
    REQUIRE(consume_scale_window_frame(color), "consume the published frame");

    clear(0xF3, 0xFFCC8844u, 0xFFFFFF00u);
    if (strcmp(stage, "shared-resolve") == 0)
        bruteforce_d3d11_test_fail(stage, 1);
    else
        gpu_scale_test_fail_init(stage);
    REQUIRE(bruteforce_d3d11_test_readback(color) &&
            ((uint32_t *)guest(color))[0] == 0xFFCC8844u,
            "guest readback completes after the failed resolve");
    REQUIRE(bruteforce_d3d11_test_pipeline(color, depth, &failed) &&
            failed.present_shared == published.present_shared && failed.present_failed,
            "the failed resolve submits nothing and abandons shared presentation");
    REQUIRE(bruteforce_d3d11_test_shared_busy(1) && bruteforce_d3d11_test_shared_busy(0),
            "the failed resolve returned the shared frame to the producer's key");
    memset(&trace, 0, sizeof trace);
    gpu_present_frame_capture((const uint32_t *)guest(color), 1,
                              xbox_FramebufferWindowNextFrameId(), &trace);
    REQUIRE(trace.route == GPU_PRESENT_CPU_UPLOAD,
            "the presenter finds no shared frame and uploads the CPU picture");

    clear(0xF3, 0xFF1188EEu, 0xFFFFFF00u);
    REQUIRE(bruteforce_d3d11_test_readback(color) &&
            ((uint32_t *)guest(color))[0] == 0xFF1188EEu &&
            bruteforce_d3d11_test_pipeline(color, depth, &later) &&
            later.present_shared == published.present_shared && later.present_failed,
            "later frames stay on the CPU presentation path");
    gpu_present_shutdown();
    DestroyWindow(window);
    puts("scaled publish failure verified");
    return 1;
}

/* RECOMP_GPU_UPSCALE_TIMING and RECOMP_GPU_UPSCALE_CAPTURE (set by the test,
 * with CAPTURE_EVERY=2 and CAPTURE_MAX=2) over five upscaled publishes of a
 * half-white, half-black picture. The test checks the written images. */
static int test_scale_upscale_diag(void)
{
    uint32_t color = xbox_ContiguousAlloc(64 * 64 * 4, 4096);
    uint32_t depth = xbox_ContiguousAlloc(64 * 64 * 4, 4096);
    enum GpuUpscaleDiagPass pass = fsr1_selected() ? GPU_UPSCALE_DIAG_FSR1
                                                   : GPU_UPSCALE_DIAG_CATMULL;
    GpuUpscaleDiagTestStats stats;
    HWND window;
    int i;

    REQUIRE(color && depth && _putenv_s("RECOMP_PRESENT_VSYNC", "0") == 0 &&
            gpu_upscale_diag_timing_enabled() && gpu_upscale_diag_capture_enabled(),
            "prepare upscale diagnostic fixture");
    window = CreateWindowExA(0, "STATIC", "upscale diagnostic fixture", WS_POPUP,
                             0, 0, 800, 600, NULL, NULL, GetModuleHandleA(NULL), NULL);
    REQUIRE(window != NULL && gpu_present_init(window, 64, 64),
            "initialize synthetic hidden D3D11 presenter");
    surface(color, 64, depth);
    clear(0xF3, 0xFF000000u, 0xFFFFFF00u);
    clear_rect(0, 0, 31, 63);
    clear(0xF0, 0xFFFFFFFFu, 0);
    clear_rect(0, 0, 63, 63);
    for (i = 0; i < 5; ++i) {
        REQUIRE(bruteforce_d3d11_test_readback(color) &&
                ((uint32_t *)guest(color))[0] == 0xFFFFFFFFu &&
                ((uint32_t *)guest(color))[63] == 0xFF000000u,
                "guest readback keeps the half-white picture");
        REQUIRE(consume_scale_window_frame(color), "consume the published frame");
    }
    gpu_upscale_diag_test_drain();
    gpu_upscale_diag_test_stats(&stats);
    REQUIRE(stats.captures == 2 && !stats.capture_failed,
            "publishes 2 and 4 are captured and the limit stops further captures");
    REQUIRE(stats.measured[pass] == 5 && stats.total_us[pass] > 0.0 &&
            !stats.measured[GPU_UPSCALE_DIAG_COPY] && !stats.measured[GPU_UPSCALE_DIAG_BOX],
            "every publish's resolve is timed under the selected filter");
    gpu_upscale_diag_report();
    gpu_present_shutdown();
    DestroyWindow(window);
    puts("upscale diagnostics verified");
    return 1;
}

static int test_scale_window_fallback(void)
{
    BruteforceD3D11TestSnapshot before, after;
    uint32_t color = xbox_ContiguousAlloc(64 * 64 * 4, 4096);
    uint32_t depth = xbox_ContiguousAlloc(64 * 64 * 4, 4096);
    uint32_t other_color = xbox_ContiguousAlloc(32 * 32 * 4, 4096);
    uint32_t other_depth = xbox_ContiguousAlloc(32 * 32 * 4, 4096);
    HWND window;

    REQUIRE(color && depth && other_color && other_depth &&
            _putenv_s("RECOMP_PRESENT_VSYNC", "0") == 0,
            "prepare flip fallback fixture");
    window = CreateWindowExA(0, "STATIC", "scale fallback fixture", WS_POPUP,
                             0, 0, 640, 480, NULL, NULL, GetModuleHandleA(NULL), NULL);
    REQUIRE(window != NULL && gpu_present_init(window, 64, 64),
            "initialize synthetic hidden D3D11 presenter");
    surface(color, 64, depth);
    clear(0xF3, 0xFF336699u, 0xFFFFFF00u);
    REQUIRE(bruteforce_d3d11_test_snapshot(color, depth, &before) &&
            before.scale == 2.0f && before.epoch == 0 &&
            !before.shared && !before.resolve && !before.staging,
            "first flip starts before any readback resources exist");
    bruteforce_d3d11_test_fail("staging-texture", 1);
    bruteforce_d3d11_test_flip();
    REQUIRE(bruteforce_d3d11_test_snapshot(color, depth, &after) &&
            memcmp(&before, &after, sizeof before) == 0,
            "first flip fallback retains resources when staging allocation fails");
    bruteforce_d3d11_test_flip();
    REQUIRE(bruteforce_d3d11_test_snapshot(color, depth, &after) &&
            after.scale == 1.0f && after.epoch == 1 &&
            after.shared && !after.resolve && after.staging,
            "first flip fallback preflights the current target");
    REQUIRE(bruteforce_d3d11_test_readback(color) &&
            bruteforce_d3d11_test_snapshot(color, depth, &before) &&
            before.scale == 1.0f && before.epoch == 1 &&
            before.shared_width == 640 && before.shared_height == 480 &&
            !before.resolve && before.staging,
            "baseline readback needs staging but no scaled resolve");
    REQUIRE(consume_scale_window_frame(color), "consume baseline shared frame");
    surface(other_color, 32, other_depth);
    clear(0xF3, 0xFF112233u, 0xFFFFFF00u);
    REQUIRE(bruteforce_d3d11_test_snapshot(color, depth, &before) &&
            before.bound_color != before.color,
            "leave a different-sized target bound after the last readback");
    REQUIRE(SetWindowPos(window, NULL, 0, 0, 800, 600,
                         SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE),
            "resize before the flip fallback");
    bruteforce_d3d11_test_fail("readback-texture", 1);
    bruteforce_d3d11_test_flip();
    REQUIRE(bruteforce_d3d11_test_snapshot(color, depth, &after) &&
            memcmp(&before, &after, sizeof before) == 0,
            "flip fallback retains all resources when readback resolve allocation fails");
    bruteforce_d3d11_test_flip();
    REQUIRE(bruteforce_d3d11_test_snapshot(color, depth, &after) &&
            after.scale == 1.25f && after.epoch == 2 &&
            after.color_width == 80 && after.depth_width == 80 &&
            after.shared_width == 800 && after.shared_height == 600 &&
            after.resolve && after.resolve_width == 64 && after.resolve_height == 64 &&
            after.staging == before.staging,
            "flip fallback retry commits the readback resolve with the output");
    REQUIRE(bruteforce_d3d11_test_readback(color) &&
            ((uint32_t *)guest(color))[0] == 0xFF336699u &&
            consume_scale_window_frame(color),
            "the migrated frame remains readable and presentable");
    gpu_present_shutdown();
    DestroyWindow(window);
    puts("flip fallback transaction verified");
    return 1;
}

static int test_scale_query(void)
{
    static const Pos p[4] = {{4, 4, 0, 1}, {8, 4, 0, 1},
                             {8, 8, 0, 1}, {4, 8, 0, 1}};
    static const uint32_t c[4] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    static const float uv[4][2] = {{0, 0}, {0, 0}, {0, 0}, {0, 0}};
    ScaleFixture f;
    unsigned i;

    REQUIRE(prepare_scale_fixture(&f), "prepare scale query fixture");
    surface(f.a, 64, f.az);
    method(0x030C, 0);
    combiners(0);
    method(0x17C8, 0);
    method(0x17CC, 1);
    draw(8, p, c, uv, 4, f.vb);
    bruteforce_d3d11_test_fail("depth-view", 1);
    REQUIRE(!bruteforce_d3d11_test_native_output(1280, 960, f.a, 1),
            "active query survives a failed scale update");
    draw(8, p, c, uv, 4, f.vb);
    REQUIRE(bruteforce_d3d11_test_native_output(1280, 960, f.a, 1),
            "active query survives a committed scale update");
    draw(8, p, c, uv, 4, f.vb);
    method(0x17CC, 0);
    report_at(f.report, 0);
    for (i = 0; i < 100000 && ((volatile uint32_t *)guest(f.report))[3] != 0; ++i) {
        nv2a_pb_exec_poll();
        Sleep(0);
    }
    REQUIRE(i < 100000, "scale visibility report completes");
    if (((uint32_t *)guest(f.report))[2] != 48) {
        fprintf(stderr, "FAIL: scale visibility expected 48, got %u\n",
                ((uint32_t *)guest(f.report))[2]);
        return 0;
    }
    puts("scale query count 48");
    method(0x17C8, 0);
    surface(f.a, 64, f.az);
    method(0x17CC, 1);
    draw(8, p, c, uv, 4, f.vb);
    surface(f.b, 32, f.bz);
    method(0x0208, 0x1128);                         /* 2x1 guest anti-aliasing */
    method(0x020C, (64 * 4) | (64 * 4) << 16);
    draw(8, p, c, uv, 4, f.vb);
    method(0x17CC, 0);
    report_at(f.report, 1);
    for (i = 0; i < 100000 && ((volatile uint32_t *)guest(f.report + 16))[3] != 0; ++i) {
        nv2a_pb_exec_poll();
        Sleep(0);
    }
    REQUIRE(i < 100000, "mixed-AA visibility report completes");
    if (((uint32_t *)guest(f.report + 16))[2] != 48) {
        fprintf(stderr, "FAIL: mixed-AA visibility expected 48, got %u\n",
                ((uint32_t *)guest(f.report + 16))[2]);
        return 0;
    }
    puts("mixed-AA target query count 48");
    return 1;
}

static int test_upscale_options(void)
{
    static const char *const invalid_filters[] = {"bicubic", "fsr", "fsr12", " fsr1", "1"};
    static const char *const invalid_sharpness[] = {"-0.1", "2.01", "nan", "inf", "0.2x", "x"};
    GpuUpscaleConfig config;
    unsigned i;

    REQUIRE(gpu_scale_parse_upscale(NULL, NULL, &config) &&
            config.filter == GPU_UPSCALE_CATMULL_ROM &&
            config.sharpness == GPU_UPSCALE_FSR1_DEFAULT_SHARPNESS,
            "unset options keep Catmull-Rom and the default sharpness");
    REQUIRE(gpu_scale_parse_upscale("", "", &config) &&
            config.filter == GPU_UPSCALE_CATMULL_ROM, "empty options are unset");
    REQUIRE(gpu_scale_parse_upscale("catmull", NULL, &config) &&
            config.filter == GPU_UPSCALE_CATMULL_ROM, "catmull selects Catmull-Rom");
    REQUIRE(gpu_scale_parse_upscale("FSR1", "0", &config) &&
            config.filter == GPU_UPSCALE_FSR1 && config.sharpness == 0.0f,
            "fsr1 is case-insensitive and 0 stops is the sharpest");
    REQUIRE(gpu_scale_parse_upscale("fsr1", "2", &config) && config.sharpness == 2.0f,
            "2 stops is accepted");
    for (i = 0; i < sizeof invalid_filters / sizeof invalid_filters[0]; ++i)
        REQUIRE(!gpu_scale_parse_upscale(invalid_filters[i], NULL, &config),
                "reject an unknown upscale filter");
    for (i = 0; i < sizeof invalid_sharpness / sizeof invalid_sharpness[0]; ++i)
        REQUIRE(!gpu_scale_parse_upscale("fsr1", invalid_sharpness[i], &config),
                "reject an out-of-range or malformed sharpness");
    puts("upscale options verified");
    return 1;
}

typedef struct Fsr1Probe {
    float min[3], max[3];
    unsigned non_finite;
} Fsr1Probe;

/* One EASU+RCAS run of a BGRA8 source into float intermediate and target. */
static int fsr1_run(const uint32_t *source, UINT sw, UINT sh, UINT tw, UINT th,
                    float sharpness, float *out)
{
    ID3D11Device *device = bruteforce_d3d11_test_device();
    ID3D11DeviceContext *context = bruteforce_d3d11_test_context();
    ID3D11Texture2D *src = NULL, *mid = NULL, *dst = NULL, *staging = NULL;
    ID3D11ShaderResourceView *src_srv = NULL, *mid_srv = NULL;
    ID3D11RenderTargetView *mid_rtv = NULL, *dst_rtv = NULL;
    D3D11_TEXTURE2D_DESC td;
    D3D11_SUBRESOURCE_DATA init;
    D3D11_MAPPED_SUBRESOURCE mapped;
    int ok = 0;
    UINT y;

    if (!device || !context)
        return 0;
    memset(&td, 0, sizeof td);
    td.Width = sw;
    td.Height = sh;
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    init.pSysMem = source;
    init.SysMemPitch = sw * 4;
    init.SysMemSlicePitch = 0;
    if (FAILED(ID3D11Device_CreateTexture2D(device, &td, &init, &src)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(device, (ID3D11Resource *)src, NULL,
                                                     &src_srv)))
        goto done;
    td.Width = tw;
    td.Height = th;
    td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;    /* keeps a NaN visible */
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    if (FAILED(ID3D11Device_CreateTexture2D(device, &td, NULL, &mid)) ||
        FAILED(ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)mid, NULL,
                                                   &mid_rtv)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(device, (ID3D11Resource *)mid, NULL,
                                                     &mid_srv)))
        goto done;
    td.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET;
    if (FAILED(ID3D11Device_CreateTexture2D(device, &td, NULL, &dst)) ||
        FAILED(ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)dst, NULL,
                                                   &dst_rtv)))
        goto done;
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(ID3D11Device_CreateTexture2D(device, &td, NULL, &staging)))
        goto done;
    if (!gpu_scale_fsr1(src_srv, sw, sh, mid_rtv, mid_srv, dst_rtv, tw, th, sharpness))
        goto done;
    ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)staging, (ID3D11Resource *)dst);
    if (FAILED(ID3D11DeviceContext_Map(context, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0,
                                       &mapped)))
        goto done;
    for (y = 0; y < th; ++y)
        memcpy(out + (size_t)y * tw * 4, (const uint8_t *)mapped.pData + (size_t)y * mapped.RowPitch,
               (size_t)tw * 16);
    ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)staging, 0);
    ok = 1;

done:
    if (staging) ID3D11Texture2D_Release(staging);
    if (dst_rtv) ID3D11RenderTargetView_Release(dst_rtv);
    if (dst) ID3D11Texture2D_Release(dst);
    if (mid_srv) ID3D11ShaderResourceView_Release(mid_srv);
    if (mid_rtv) ID3D11RenderTargetView_Release(mid_rtv);
    if (mid) ID3D11Texture2D_Release(mid);
    if (src_srv) ID3D11ShaderResourceView_Release(src_srv);
    if (src) ID3D11Texture2D_Release(src);
    return ok;
}

static void fsr1_probe(const float *out, UINT x0, UINT x1, UINT y0, UINT y1, UINT width,
                       Fsr1Probe *probe)
{
    UINT x, y, c;
    for (c = 0; c < 3; ++c) {
        probe->min[c] = INFINITY;
        probe->max[c] = -INFINITY;
    }
    probe->non_finite = 0;
    for (y = y0; y < y1; ++y)
        for (x = x0; x < x1; ++x)
            for (c = 0; c < 3; ++c) {
                float v = out[((size_t)y * width + x) * 4 + c];
                if (!isfinite(v)) {
                    probe->non_finite++;
                    continue;
                }
                if (v < probe->min[c]) probe->min[c] = v;
                if (v > probe->max[c]) probe->max[c] = v;
            }
}

#define FSR1_SW 32u
#define FSR1_SH 24u

static int fsr1_flat(uint32_t argb, UINT tw, UINT th, float sharpness, float *out)
{
    static uint32_t source[FSR1_SW * FSR1_SH];
    const float expected[3] = {((argb >> 16) & 0xFF) / 255.0f, ((argb >> 8) & 0xFF) / 255.0f,
                               (argb & 0xFF) / 255.0f};
    Fsr1Probe probe;
    unsigned i, c;
    for (i = 0; i < FSR1_SW * FSR1_SH; ++i)
        source[i] = argb;
    REQUIRE(fsr1_run(source, FSR1_SW, FSR1_SH, tw, th, sharpness, out), "run FSR 1 on a flat source");
    fsr1_probe(out, 0, tw, 0, th, tw, &probe);
    if (probe.non_finite) {
        fprintf(stderr, "FAIL: flat %08X gave %u non-finite channels\n", argb, probe.non_finite);
        return 0;
    }
    for (c = 0; c < 3; ++c)
        if (fabsf(probe.min[c] - expected[c]) > 2.0f / 255.0f ||
            fabsf(probe.max[c] - expected[c]) > 2.0f / 255.0f) {
            fprintf(stderr, "FAIL: flat %08X channel %u spans %f..%f, expected %f\n",
                    argb, c, probe.min[c], probe.max[c], expected[c]);
            return 0;
        }
    return 1;
}

static int test_fsr1_pixels(void)
{
    static uint32_t source[FSR1_SW * FSR1_SH];
    static float out[(FSR1_SW * 2) * (FSR1_SH * 2) * 4];
    static const UINT sizes[][2] = {{FSR1_SW * 2, FSR1_SH * 2}, {FSR1_SW * 3 / 2, FSR1_SH * 3 / 2},
                                    {FSR1_SW + 1, FSR1_SH}};
    static const float sharpness[] = {0.0f, GPU_UPSCALE_FSR1_DEFAULT_SHARPNESS, 2.0f};
    uint32_t easu[16], rcas[4];
    float value;
    Fsr1Probe probe;
    unsigned i, s, x, y, c;

    REQUIRE(bruteforce_d3d11_test_initialize_device(), "initialize scaled device with FSR 1");
    gpu_scale_fsr1_constants(FSR1_SW, FSR1_SH, FSR1_SW * 2, FSR1_SH * 2, 0.0f, easu, rcas);
    memcpy(&value, &easu[0], sizeof value);
    REQUIRE(value == 0.5f, "EASU maps a 2x output pixel to half an input pixel");
    memcpy(&value, &easu[2], sizeof value);
    REQUIRE(value == -0.25f, "EASU centres the 2x output pixel");
    memcpy(&value, &rcas[0], sizeof value);
    REQUIRE(value == 1.0f, "zero stops is full RCAS sharpness");
    gpu_scale_fsr1_constants(FSR1_SW, FSR1_SH, FSR1_SW * 2, FSR1_SH * 2, 2.0f, easu, rcas);
    memcpy(&value, &rcas[0], sizeof value);
    REQUIRE(value == 0.25f, "two stops quarter the RCAS sharpness");

    for (s = 0; s < sizeof sizes / sizeof sizes[0]; ++s)
        for (i = 0; i < sizeof sharpness / sizeof sharpness[0]; ++i) {
            UINT tw = sizes[s][0], th = sizes[s][1];
            REQUIRE(fsr1_flat(0xFF8040C0u, tw, th, sharpness[i], out) &&
                    fsr1_flat(0xFF000000u, tw, th, sharpness[i], out) &&
                    fsr1_flat(0xFFFFFFFFu, tw, th, sharpness[i], out),
                    "flat colours stay flat, including black and white");

            for (y = 0; y < FSR1_SH; ++y)        /* vertical black/white edge */
                for (x = 0; x < FSR1_SW; ++x)
                    source[y * FSR1_SW + x] = x < FSR1_SW / 2 ? 0xFF000000u : 0xFFFFFFFFu;
            REQUIRE(fsr1_run(source, FSR1_SW, FSR1_SH, tw, th, sharpness[i], out),
                    "run FSR 1 on an edge");
            fsr1_probe(out, 0, tw, 0, th, tw, &probe);
            REQUIRE(!probe.non_finite, "edge output is finite");
            for (c = 0; c < 3; ++c)
                REQUIRE(probe.min[c] >= -1.0f / 1024.0f && probe.max[c] <= 1.0f + 1.0f / 1024.0f,
                        "edge output stays within the source range");
            fsr1_probe(out, 0, tw / 4, 0, th, tw, &probe);
            REQUIRE(probe.max[0] < 1.0f / 255.0f, "far black side stays black");
            fsr1_probe(out, tw * 3 / 4, tw, 0, th, tw, &probe);
            REQUIRE(probe.min[0] > 254.0f / 255.0f, "far white side stays white");

            for (y = 0; y < FSR1_SH; ++y)        /* one-pixel checker */
                for (x = 0; x < FSR1_SW; ++x)
                    source[y * FSR1_SW + x] = (x ^ y) & 1 ? 0xFFE0C0A0u : 0xFF201008u;
            REQUIRE(fsr1_run(source, FSR1_SW, FSR1_SH, tw, th, sharpness[i], out),
                    "run FSR 1 on a checker");
            fsr1_probe(out, 0, tw, 0, th, tw, &probe);
            REQUIRE(!probe.non_finite, "checker output is finite");
            for (c = 0; c < 3; ++c)
                REQUIRE(probe.min[c] >= -1.0f / 1024.0f && probe.max[c] <= 1.0f + 1.0f / 1024.0f,
                        "RCAS's limiter keeps checker output within 0 to 1");
            printf("checker %ux%u sharpness %.1f: red %.4f..%.4f (source %.4f..%.4f)\n",
                   tw, th, sharpness[i], probe.min[0], probe.max[0], 0x20 / 255.0f, 0xE0 / 255.0f);
        }
    puts("FSR 1 pixels verified");
    return 1;
}

static int test_pipeline_clean(const char *path)
{
    uint32_t color = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    BruteforceD3D11PipelineStats stats;
    FILE *f = fopen(path, "wb");
    int elide = getenv("RECOMP_GPU_SKIP_CLEAN_READBACK") &&
                strcmp(getenv("RECOMP_GPU_SKIP_CLEAN_READBACK"), "1") == 0 &&
                !getenv("RECOMP_FRAME_STATS") && !getenv("RECOMP_FB_DUMP") &&
                !getenv("RECOMP_FB_DUMP_FLIPS") && !getenv("RECOMP_PRESENTER_CAPTURE");

    REQUIRE(color && f, "initialize clean readback fixture");
    identity_matrix();
    surface(color, B_SIZE, 0);
    clear(0xF0, 0xFF112233u, 0);
    REQUIRE(save_frame(f, color), "save mirrored full clear");
    ((uint32_t *)guest(color))[0] = 0xFFABCDEFu;
    REQUIRE(save_frame(f, color), "save guest-written frame");
    method(0x030C, 0);
    method(0x035C, 0);
    screen_quad(0xFF40A020u);
    REQUIRE(save_frame(f, color), "save GPU-dirty frame");
    REQUIRE(save_frame(f, color), "save unchanged GPU frame");
    REQUIRE(fclose(f) == 0, "close clean readback fixture");
    REQUIRE(bruteforce_d3d11_test_pipeline(color, 0, &stats), "inspect clean readbacks");
    elide = elide && !gpu_scale_requested();
    REQUIRE(stats.coherent == (elide ? 2u : 0u) &&
            stats.readbacks == (elide ? 2u : 4u),
            "only proven-coherent frames elide readback");
    printf("clean readback copies %u coherent %u\n", stats.readbacks, stats.coherent);
    return 1;
}

static int test_pipeline_guest_coherence(const char *mode)
{
    uint32_t color = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t raced;
    BruteforceD3D11PipelineStats stats;
    Nv2aTexture texture = {0};
    unsigned levels;

    REQUIRE(color, "allocate coherence race fixture");
    identity_matrix();
    surface(color, B_SIZE, 0);
    if (strstr(mode, "seed")) {
        *(uint32_t *)guest(color) = 0xFF112233u;
        bruteforce_d3d11_test_fail("guest-change-seed", 1);
        clear(2, 0, 0);
    } else {
        if (strstr(mode, "mirror"))
            bruteforce_d3d11_test_fail("guest-change-mirror", 1);
        clear(0xF0, 0xFF112233u, 0);
    }
    REQUIRE(bruteforce_d3d11_test_pipeline(color, 0, &stats),
            "inspect clear coherence");
    if (strstr(mode, "mirror") || strstr(mode, "seed")) {
        REQUIRE(!stats.guest_exact, "a raced clear mirror or seed is not byte-exact");
    } else {
        REQUIRE(stats.guest_exact, "an unchanged clear mirror is byte-exact");
    }
    if (strstr(mode, "upload")) {
        *(uint32_t *)guest(color) ^= 2u;
        bruteforce_d3d11_test_fail("guest-change-upload", 1);
    }
    texture.offset = color;
    texture.width = texture.height = B_SIZE;
    texture.pitch = B_SIZE * 4;
    texture.color = 0x12;
    if (strstr(mode, "seed") || strstr(mode, "mirror") || strstr(mode, "upload"))
        REQUIRE(!bruteforce_d3d11_test_texture(&texture, 0, 0, &levels),
                "a raced seed, mirror or upload cannot publish a stale GPU alias");
    if (strstr(mode, "wait"))
        bruteforce_d3d11_test_fail("guest-change-wait", 1);
    if (strstr(mode, "readback")) {
        method(0x030C, 0);
        method(0x035C, 0);
        screen_quad(0xFF40A020u);
        bruteforce_d3d11_test_fail("guest-change-readback", 1);
    }
    if (strstr(mode, "readback"))
        REQUIRE(!bruteforce_d3d11_test_readback(color),
                "a raced readback reports failure before the flip");
    else
        REQUIRE(bruteforce_d3d11_test_readback(color),
                "resolve the raced surface through readback");
    REQUIRE(bruteforce_d3d11_test_pipeline(color, 0, &stats),
            "inspect the raced surface readback");
    REQUIRE(stats.readbacks == 1 && stats.coherent == 0,
            "a raced surface retains the ordinary GPU copy");
    if (strstr(mode, "readback")) {
        raced = *(uint32_t *)guest(color);
        REQUIRE(!stats.guest_exact, "a raced readback shadow is not byte-exact");
        REQUIRE(!bruteforce_d3d11_test_texture(&texture, 0, 0, &levels),
                "a raced readback cannot publish a stale GPU alias");
        REQUIRE(bruteforce_d3d11_test_readback(color) &&
                bruteforce_d3d11_test_pipeline(color, 0, &stats) &&
                stats.readbacks == 2 && stats.coherent == 0 &&
                *(uint32_t *)guest(color) == (raced ^ 1u),
                "the next flip does not trust a raced readback snapshot");
    } else {
        uint32_t expected = 0xFF112233u ^ (strstr(mode, "upload") ? 2u : 0u);
        REQUIRE(*(uint32_t *)guest(color) == expected,
                "ordinary readback restores the GPU's captured image");
    }
    puts("guest coherence race safely fell back");
    return 1;
}

/* A linear texture wholly inside a GPU-owned colour surface, with its pitch,
 * starting after the first byte (the glow chain samples its bright pass this
 * way, skipping letterbox rows). It is sampled from a copy of that
 * sub-rectangle, at each stage separately, and drawn rather than rejected. */
static int test_color_region_alias(void)
{
    const uint32_t pitch = B_SIZE * 4, black = 0xFF000000u, red = 0xFFFF0000u;
    const uint32_t blue = 0xFF0000FFu;
    uint32_t src = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t dst = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t vb = xbox_ContiguousAlloc(4096, 4096);
    Nv2aTexture t = {0}, u;
    ID3D11ShaderResourceView *view, *other;
    unsigned levels;
    uint32_t color;
    int strict = getenv("RECOMP_GPU_TEXTURE_BOUNDS") &&
                 strcmp(getenv("RECOMP_GPU_TEXTURE_BOUNDS"), "1") == 0;

    REQUIRE(src && dst && vb, "allocate region alias surfaces");
    if (strict)
        REQUIRE(xbox_GuestBoundsRegister(src, B_SIZE * B_SIZE * 4) &&
                xbox_GuestBoundsRegister(dst, B_SIZE * B_SIZE * 4),
                "register region alias surface bounds");
    identity_matrix();
    surface(src, B_SIZE, 0);
    clear_rect(0, 0, B_SIZE - 1, B_SIZE - 1);
    clear(0xF0, black, 0);
    clear_rect(8, 16, 23, 31);                       /* red 16x16 block at (8, 16) */
    clear(0xF0, red, 0);
    clear_rect(40, 40, 47, 47);                      /* blue 8x8 block at (40, 40) */
    clear(0xF0, blue, 0);
    clear_rect(0, 0, B_SIZE - 1, B_SIZE - 1);

    t.offset = src + 16 * pitch + 8 * 4; t.width = t.height = 16; t.pitch = pitch;
    t.color = 0x12;
    view = bruteforce_d3d11_test_texture(&t, 0, 0, &levels);
    REQUIRE(view && bruteforce_test_srv_pixel(view, 0, 0, &color) && color == red &&
            bruteforce_test_srv_pixel(view, 15, 15, &color) && color == red,
            "the bound target's sub-rectangle is copied at its offset");
    u = t;
    u.offset = src + 15 * pitch + 7 * 4;
    u.width = u.height = 4;                          /* texel (3, 3) is red at scale 1 or 2 */
    other = bruteforce_d3d11_test_texture(&u, 0, 1, &levels);
    REQUIRE(other && bruteforce_test_srv_pixel(other, 0, 0, &color) && color == black &&
            bruteforce_test_srv_pixel(other, 3, 3, &color) && color == red,
            "a second region keeps the row and column offsets");
    REQUIRE(bruteforce_test_srv_pixel(view, 15, 15, &color) && color == red,
            "a region copied for another stage does not replace this stage's copy");
    u.offset = src + 40 * pitch + 40 * 4;
    u.width = u.height = 8;
    other = bruteforce_d3d11_test_texture(&u, 0, 1, &levels);
    REQUIRE(other && bruteforce_test_srv_pixel(other, 4, 4, &color) && color == blue,
            "a stage's region copy follows a new offset and size");
    u.offset = src + 60 * pitch + 60 * 4;
    REQUIRE(!bruteforce_d3d11_test_texture(&u, 0, 1, &levels),
            "a region extending past the surface is still rejected");
    u.offset = src + 16 * pitch + 8 * 4 + 2;
    u.width = u.height = 4;
    REQUIRE(!bruteforce_d3d11_test_texture(&u, 0, 1, &levels),
            "a region not aligned to a pixel is still rejected");

    surface(dst, B_SIZE, 0);
    clear(0xF0, black, 0);
    texture_linear_stage(0, t.offset, 16, 16, pitch, 0x12);
    combiners(1);
    sample_quad(2, 2, 8.0f, 8.0f, vb);
    REQUIRE(bruteforce_d3d11_test_readback(dst) &&
            ((uint32_t *)guest(dst))[5 * B_SIZE + 5] == red,
            "a draw sampling a surface region is drawn, not rejected");
    if (strict) {
        REQUIRE(xbox_GuestBoundsUnregister(src) && xbox_GuestBoundsUnregister(dst),
                "unregister region alias surface bounds");
    }
    puts("color surface region aliases verified");
    return 1;
}

static int test_color_texture_aliases(void)
{
    uint32_t prefix = xbox_ContiguousAlloc(4096, 4096);
    uint32_t a = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t b = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t vb = xbox_ContiguousAlloc(4096, 4096);
    uint32_t c = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t dirty_resize = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t clean_resize = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t race_resize = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t migrated_resize = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t protected_surface = xbox_ContiguousAlloc(B_SIZE * (B_SIZE * 4 + 16), 4096);
    uint32_t tiled = XBOX_TILED_BASE + (c - XBOX_CONTIG_BASE);
    uint32_t color, saved, reused, i;
    uint8_t *protected_bytes = (uint8_t *)guest(protected_surface);
    uint32_t *executable_page;
    Nv2aTexture t = {0};
    ID3D11ShaderResourceView *view;
    BruteforceD3D11TestSnapshot state;
    BruteforceD3D11PipelineStats stats;
    DWORD old, ignored;
    MEMORY_BASIC_INFORMATION info;
    unsigned levels;
    int strict = getenv("RECOMP_GPU_TEXTURE_BOUNDS") &&
                 strcmp(getenv("RECOMP_GPU_TEXTURE_BOUNDS"), "1") == 0;

    REQUIRE(prefix && a && b && vb && c && dirty_resize && clean_resize &&
            race_resize && migrated_resize && protected_surface && prefix + 4096 == a,
            "allocate adjacent synthetic color surfaces");
    if (strict)
        REQUIRE(xbox_GuestBoundsRegister(a, B_SIZE * B_SIZE * 4) &&
                xbox_GuestBoundsRegister(b, B_SIZE * B_SIZE * 4),
                "register exact logical bounds for color surfaces");
    t.offset = a; t.width = t.height = B_SIZE; t.pitch = B_SIZE * 4; t.color = 0x12;
    identity_matrix();
    surface(a, B_SIZE, 0);
    clear(0xF0, 0xFFFF0000u, 0);
    combiners(0);
    method(0x030C, 0);
    method(0x035C, 0);
    screen_quad(0xFF00FF00u);
    view = bruteforce_d3d11_test_texture(&t, 0, 0, &levels);
    REQUIRE(view && bruteforce_test_srv_pixel(view, 8, 8, &color) && color == 0xFF00FF00u,
            "currently bound target samples an ordered GPU snapshot");
    REQUIRE(bruteforce_d3d11_test_snapshot(a, 0, &state) && state.bound_color == state.color,
            "snapshot restores the current render target");
    texture_linear(a, B_SIZE);
    combiners(1);
    sample_quad(2, 2, 0.03f, 0.03f, vb);
    view = bruteforce_d3d11_test_texture(&t, 0, 0, &levels);
    REQUIRE(view && bruteforce_test_srv_pixel(view, 5, 5, &color) && color == 0xFF00FF00u,
            "drawing with the current target alias retains GPU content");

    saved = *(uint32_t *)guest(a);
    *(uint32_t *)guest(a) ^= 1u;
    REQUIRE(!bruteforce_d3d11_test_texture(&t, 0, 0, &levels),
            "guest write conflicting with dirty GPU data rejects the alias");
    *(uint32_t *)guest(a) = saved;
    REQUIRE(VirtualProtect(guest(a), 4096, PAGE_READWRITE | PAGE_GUARD, &old),
            "guard an aliased surface page");
    REQUIRE(!bruteforce_d3d11_test_texture(&t, 0, 0, &levels),
            "unreadable surface shadow rejects the alias");
    REQUIRE(VirtualQuery(guest(a), &info, sizeof info) == sizeof info &&
            (info.Protect & PAGE_GUARD), "alias check preserves the guard page");
    REQUIRE(VirtualProtect(guest(a), 4096, old, &ignored), "restore alias page");

    t.offset = a + 4; t.width = t.height = 4; t.pitch = 16;
    REQUIRE(!bruteforce_d3d11_test_texture(&t, 0, 0, &levels),
            "partial GPU-owned surface overlap is rejected");
    t.offset = a - 16; t.width = 8; t.height = 1; t.pitch = 32;
    REQUIRE(!bruteforce_d3d11_test_texture(&t, 0, 0, &levels),
            "overlap beginning before the surface is rejected");

    surface(b, B_SIZE, 0);
    clear(0xF0, 0xFF000000u, 0);
    texture_linear_stage(0, a + 4, 4, 4, 16, 0x12);
    combiners(1);
    sample_quad(2, 2, 0.03f, 0.03f, vb);
    REQUIRE(bruteforce_d3d11_test_readback(b) &&
            ((uint32_t *)guest(b))[5 * B_SIZE + 5] == 0xFF000000u,
            "unsafe partial alias rejects the draw rather than using a null texture");
    t.offset = a; t.width = t.height = B_SIZE; t.pitch = B_SIZE * 4;
    view = bruteforce_d3d11_test_texture(&t, 0, 0, &levels);
    REQUIRE(view && bruteforce_test_srv_pixel(view, 8, 8, &color) && color == 0xFF00FF00u,
            "noncurrent GPU-owned surface remains sampleable");

    if (strict) {
        REQUIRE(xbox_GuestBoundsUnregister(a) &&
                xbox_GuestBoundsRegister(a, B_SIZE * B_SIZE * 4),
                "replace a logical surface suballocation within its live parent");
        for (i = 0; i < B_SIZE * B_SIZE; ++i)
            ((uint32_t *)guest(a))[i] = 0xFF0000FFu;
        view = bruteforce_d3d11_test_texture(&t, 0, 0, &levels);
        REQUIRE(view && bruteforce_test_srv_pixel(view, 8, 8, &color) && color == 0xFF0000FFu,
                "logical range reuse cannot expose the old GPU-owned surface");
        surface(a, B_SIZE, 0);
        clear(2, 0, 0);
        REQUIRE(bruteforce_d3d11_test_readback(a) &&
                ((uint32_t *)guest(a))[8 * B_SIZE + 8] == 0xFF0000FFu,
                "recreated logical surface uses the replacement range");
        REQUIRE(xbox_GuestBoundsUnregister(a), "unregister the old logical range");
    }
    REQUIRE(xbox_ContiguousFree(a), "free GPU-owned surface allocation");
    REQUIRE(!bruteforce_d3d11_test_texture(&t, 0, 0, &levels),
            "a freed GPU-owned allocation cannot fall back to stale guest bytes");
    reused = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    REQUIRE(reused == a, "reuse the surface address");
    if (strict)
        REQUIRE(xbox_GuestBoundsRegister(a, B_SIZE * B_SIZE * 4),
                "register the reused parent allocation");
    for (i = 0; i < B_SIZE * B_SIZE; ++i)
        ((uint32_t *)guest(a))[i] = 0xFF0000FFu;
    view = bruteforce_d3d11_test_texture(&t, 0, 0, &levels);
    REQUIRE(view && bruteforce_test_srv_pixel(view, 8, 8, &color) && color == 0xFF0000FFu,
            "reused allocation cannot alias the previous GPU surface");
    surface(a, B_SIZE, 0);
    clear(2, 0, 0);
    REQUIRE(bruteforce_d3d11_test_readback(a) &&
            ((uint32_t *)guest(a))[8 * B_SIZE + 8] == 0xFF0000FFu,
            "recreated color surface is seeded from the new allocation");

    REQUIRE(VirtualQuery(guest(tiled), &info, sizeof info) == sizeof info &&
            info.State == MEM_COMMIT, "tiled aperture is mapped in this fixture");
    if (strict)
        REQUIRE(xbox_GuestBoundsRegister(tiled, B_SIZE * B_SIZE * 4),
                "register tiled color surface bounds");
    surface(c, B_SIZE, 0);
    method(0x0210, tiled);
    clear(0xF0, 0xFFFF0000u, 0);
    t.offset = tiled;
    view = bruteforce_d3d11_test_texture(&t, 0, 0, &levels);
    REQUIRE(view && bruteforce_test_srv_pixel(view, 8, 8, &color) &&
            color == 0xFFFF0000u, "tiled surface receives the GPU clear");
    clear(0x10, 0xFFFF0000u, 0);
    REQUIRE(bruteforce_d3d11_test_snapshot(tiled, 0, &state) &&
            state.bound_color == state.color, "tiled surface is tracked and bound");
    REQUIRE(bruteforce_d3d11_test_pipeline(tiled, 0, &stats) && stats.gpu_dirty,
            "partial tiled clear remains GPU-owned");
    view = bruteforce_d3d11_test_texture(&t, 0, 0, &levels);
    REQUIRE(view && bruteforce_test_srv_pixel(view, 8, 8, &color),
            "tiled render target exposes a readable GPU snapshot");
    if (color != 0xFFFF0000u)
        fprintf(stderr, "FAIL: tiled snapshot pixel is %08X, expected FFFF0000\n", color);
    REQUIRE(color == 0xFFFF0000u,
            "tiled render target can be sampled through its ordered GPU snapshot");
    surface(b, B_SIZE, 0);
    clear(0xF0, 0xFF000000u, 0);
    REQUIRE(xbox_ContiguousFree(c), "free the tiled surface's tracked parent");
    REQUIRE(!bruteforce_d3d11_test_texture(&t, 0, 0, &levels),
            "a freed tiled surface cannot fall back to stale guest bytes");
    if (strict) {
        uint32_t remaining;
        REQUIRE(!xbox_GuestBoundsIdentity(tiled, &remaining) &&
                xbox_GuestBoundsUnregister(tiled), "tiled bounds expire with the parent");
    }
    reused = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    REQUIRE(reused == c, "reuse the tiled surface's parent address");
    if (strict)
        REQUIRE(xbox_GuestBoundsRegister(tiled, B_SIZE * B_SIZE * 4),
                "register the reused tiled range");
    for (i = 0; i < B_SIZE * B_SIZE; ++i)
        ((uint32_t *)guest(c))[i] = 0xFF0000FFu;
    view = bruteforce_d3d11_test_texture(&t, 0, 0, &levels);
    REQUIRE(view && bruteforce_test_srv_pixel(view, 8, 8, &color) && color == 0xFF0000FFu,
            "reused tiled backing cannot expose the previous GPU surface");
    REQUIRE(vb == b + B_SIZE * B_SIZE * 4 &&
            VirtualProtect(guest(vb), 4096, PAGE_READWRITE | PAGE_GUARD, &old),
            "guard the page after the short-pitch surface");
    surface(b + 256, B_SIZE, 0);
    method(0x020C, B_SIZE * 4 - 4);
    clear(0xF0, 0xFFFF0000u, 0);
    t.offset = b + 256;
    t.pitch = B_SIZE * 4 - 4;
    REQUIRE(!bruteforce_d3d11_test_texture(&t, 0, 0, &levels),
            "a GPU-owned short-pitch surface cannot be treated as an exact alias");
    REQUIRE(VirtualQuery(guest(vb), &info, sizeof info) == sizeof info &&
            (info.Protect & PAGE_GUARD), "short-pitch clear preserves the following guard page");
    REQUIRE(VirtualProtect(guest(vb), 4096, old, &ignored),
            "restore the page after the short-pitch surface");

    if (strict)
        REQUIRE(xbox_GuestBoundsRegister(dirty_resize, B_SIZE * B_SIZE * 4) &&
                xbox_GuestBoundsRegister(clean_resize, B_SIZE * B_SIZE * 4) &&
                xbox_GuestBoundsRegister(race_resize, B_SIZE * B_SIZE * 4) &&
                xbox_GuestBoundsRegister(migrated_resize, B_SIZE * B_SIZE * 4) &&
                xbox_GuestBoundsRegister(protected_surface, B_SIZE * (B_SIZE * 4 + 16)),
                "register resized surface bounds");
    surface(dirty_resize, B_SIZE / 2, 0);
    clear(0xF0, 0xFFFF0000u, 0);
    clear(0x10, 0xFFFF0000u, 0);
    *(uint32_t *)guest(dirty_resize) = 0xFF0000FFu;
    surface(dirty_resize, B_SIZE, 0);
    clear(2, 0, 0);
    t.offset = dirty_resize;
    t.pitch = B_SIZE * 4;
    REQUIRE(!bruteforce_d3d11_test_texture(&t, 0, 0, &levels),
            "a guest write conflicting with a dirty layout change rejects the alias");
    *(uint32_t *)guest(dirty_resize) = 0xFFFF0000u;
    REQUIRE(!bruteforce_d3d11_test_texture(&t, 0, 0, &levels),
            "an ambiguous replacement stays rejected after restoring guest bytes");
    clear(0xF0, 0xFF00FF00u, 0);
    view = bruteforce_d3d11_test_texture(&t, 0, 0, &levels);
    REQUIRE(view && bruteforce_test_srv_pixel(view, 0, 0, &color) &&
            color == 0xFF00FF00u, "a full clear resolves an ambiguous replacement");

    surface(race_resize, B_SIZE / 2, 0);
    clear(0xF0, 0xFFFF0000u, 0);
    clear(0x10, 0xFFFF0000u, 0);
    surface(race_resize, B_SIZE, 0);
    bruteforce_d3d11_test_fail("guest-change-seed", 1);
    clear(2, 0, 0);
    t.offset = race_resize;
    REQUIRE(!bruteforce_d3d11_test_texture(&t, 0, 0, &levels),
            "a raced migration cannot publish the replacement alias");
    *(uint32_t *)guest(race_resize) = 0xFFFF0000u;
    REQUIRE(!bruteforce_d3d11_test_texture(&t, 0, 0, &levels) &&
            bruteforce_d3d11_test_readback(race_resize) &&
            bruteforce_d3d11_test_texture(&t, 0, 0, &levels),
            "a raced migration remains ambiguous until readback");

    surface(migrated_resize, B_SIZE / 2, 0);
    clear(0xF0, 0xFFFF0000u, 0);
    clear(0x10, 0xFFFF0000u, 0);
    surface(migrated_resize, B_SIZE, 0);
    clear(2, 0, 0);
    t.offset = migrated_resize;
    REQUIRE(bruteforce_d3d11_test_pipeline(migrated_resize, 0, &stats),
            "inspect the replacement layout");
    if (gpu_scale_requested()) {
        REQUIRE(stats.gpu_dirty, "GPU-migrated layouts retain their ownership");
        *(uint32_t *)guest(migrated_resize) = 0xFF0000FFu;
        REQUIRE(!bruteforce_d3d11_test_texture(&t, 0, 0, &levels),
                "a write after GPU migration rejects the alias");
    } else {
        REQUIRE(!bruteforce_d3d11_test_texture(&t, 0, 0, &levels) &&
                bruteforce_d3d11_test_readback(migrated_resize) &&
                bruteforce_d3d11_test_texture(&t, 0, 0, &levels),
                "an unscaled GPU-owned replacement resolves through readback");
    }

    surface(clean_resize, B_SIZE / 2, 0);
    clear(0xF0, 0xFFFF0000u, 0);
    *(uint32_t *)guest(clean_resize) = 0xFF0000FFu;
    surface(clean_resize, B_SIZE, 0);
    clear(2, 0, 0);
    t.offset = clean_resize;
    view = bruteforce_d3d11_test_texture(&t, 0, 0, &levels);
    REQUIRE(view && bruteforce_test_srv_pixel(view, 0, 0, &color) &&
            color == 0xFF0000FFu, "a clean layout change seeds from current guest bytes");

    surface(protected_surface, B_SIZE, 0);
    clear(0xF0, 0xFFFF0000u, 0);
    t.offset = protected_surface;
    REQUIRE(VirtualProtect(guest(protected_surface), 4096, PAGE_READONLY, &old),
            "reprotect color output as read-only");
    clear(0xF0, 0xFF00FF00u, 0);
    REQUIRE(*(uint32_t *)guest(protected_surface) == 0xFFFF0000u &&
            !bruteforce_d3d11_test_texture(&t, 0, 0, &levels),
            "a read-only clear mirror fails without overwriting guest bytes");
    REQUIRE(VirtualProtect(guest(protected_surface), 4096, old, &ignored) &&
            bruteforce_d3d11_test_readback(protected_surface) &&
            *(uint32_t *)guest(protected_surface) == 0xFF00FF00u,
            "a restored clear mirror resolves through readback");

    executable_page = (uint32_t *)VirtualAlloc(NULL, 4096, MEM_RESERVE | MEM_COMMIT,
                                               PAGE_EXECUTE_READWRITE);
    REQUIRE(executable_page, "allocate synthetic executable page");
    *executable_page = 0x11223344u;
    color = 0x55667788u;
    REQUIRE(VirtualProtect(executable_page, 4096, PAGE_EXECUTE_READ, &old) &&
            !bruteforce_d3d11_test_guarded_write(executable_page, &color, sizeof color) &&
            *executable_page == 0x11223344u &&
            VirtualQuery(executable_page, &info, sizeof info) == sizeof info &&
            info.Protect == PAGE_EXECUTE_READ,
            "checked writes do not bypass executable read-only protection");
    REQUIRE(VirtualProtect(executable_page, 4096, old, &ignored) &&
            bruteforce_d3d11_test_guarded_write(executable_page, &color, sizeof color) &&
            *executable_page == color && VirtualFree(executable_page, 0, MEM_RELEASE),
            "checked writes succeed after executable page protection is restored");

    REQUIRE(VirtualProtect(guest(protected_surface), 4096, PAGE_READWRITE | PAGE_GUARD, &old),
            "guard color output before a full clear");
    clear(0xF0, 0xFF0000FFu, 0);
    REQUIRE(VirtualQuery(guest(protected_surface), &info, sizeof info) == sizeof info &&
            (info.Protect & PAGE_GUARD), "clear mirror preserves the guard flag");
    REQUIRE(VirtualProtect(guest(protected_surface), 4096, old, &ignored) &&
            bruteforce_d3d11_test_readback(protected_surface) &&
            *(uint32_t *)guest(protected_surface) == 0xFF0000FFu,
            "a guarded clear resolves after protection is restored");

    clear(0x10, 0xFF0000FFu, 0);
    REQUIRE(VirtualProtect(guest(protected_surface), 4096, PAGE_READONLY, &old),
            "reprotect color output before readback");
    REQUIRE(!bruteforce_d3d11_test_readback(protected_surface) &&
            *(uint32_t *)guest(protected_surface) == 0xFF0000FFu,
            "read-only readback fails without a guest write or crash");
    REQUIRE(VirtualProtect(guest(protected_surface), 4096, old, &ignored) &&
            bruteforce_d3d11_test_readback(protected_surface),
            "readback succeeds after write access is restored");

    REQUIRE(VirtualProtect(guest(protected_surface), 4096, PAGE_READWRITE | PAGE_GUARD, &old),
            "guard color output before readback");
    REQUIRE(!bruteforce_d3d11_test_readback(protected_surface) &&
            VirtualQuery(guest(protected_surface), &info, sizeof info) == sizeof info &&
            (info.Protect & PAGE_GUARD), "readback preserves the guard flag");
    REQUIRE(VirtualProtect(guest(protected_surface), 4096, old, &ignored) &&
            bruteforce_d3d11_test_readback(protected_surface),
            "guarded readback succeeds after protection is restored");

    bruteforce_d3d11_test_fail("guest-guard-readback", 1);
    REQUIRE(!bruteforce_d3d11_test_readback(protected_surface) &&
            VirtualQuery(guest(protected_surface), &info, sizeof info) == sizeof info &&
            (info.Protect & PAGE_GUARD),
            "readback reports and preserves a guard installed after the write");
    REQUIRE(VirtualProtect(guest(protected_surface), 4096, PAGE_READWRITE, &ignored) &&
            !bruteforce_d3d11_test_texture(&t, 0, 0, &levels) &&
            bruteforce_d3d11_test_readback(protected_surface) &&
            bruteforce_d3d11_test_texture(&t, 0, 0, &levels),
            "a failed post-write check rejects aliases until a successful retry");

    for (i = 0; i < B_SIZE; ++i)
        protected_bytes[i * (B_SIZE * 2 + 1) + B_SIZE * 2] = 0xD5;
    surface(protected_surface, B_SIZE, 0);
    method(0x0208, 0x123);
    method(0x020C, B_SIZE * 2 + 1);
    clear(0xF0, 0xFFFF0000u, 0);
    for (i = 0; i < B_SIZE; ++i)
        REQUIRE(protected_bytes[i * (B_SIZE * 2 + 1) + B_SIZE * 2] == 0xD5,
                "a padded clear leaves row padding intact");
    REQUIRE(VirtualProtect(protected_bytes + 4096, 4096, PAGE_READONLY, &old),
            "reprotect a middle page of a padded color surface");
    clear(0xF0, 0xFF00FF00u, 0);
    t.pitch = B_SIZE * 2 + 1;
    t.color = 0x11;
    REQUIRE(protected_bytes[0] == 0xE0 && protected_bytes[1] == 0x07 &&
            protected_bytes[(B_SIZE - 1) * (B_SIZE * 2 + 1)] == 0x00 &&
            protected_bytes[(B_SIZE - 1) * (B_SIZE * 2 + 1) + 1] == 0xF8 &&
            !bruteforce_d3d11_test_texture(&t, 0, 0, &levels),
            "a partial padded clear rejects the uncertain GPU alias");
    REQUIRE(VirtualProtect(protected_bytes + 4096, 4096, old, &ignored) &&
            bruteforce_d3d11_test_readback(protected_surface),
            "readback resolves a partial padded clear");
    for (i = 0; i < B_SIZE; ++i)
        REQUIRE(protected_bytes[i * (B_SIZE * 2 + 1)] == 0xE0 &&
                protected_bytes[i * (B_SIZE * 2 + 1) + 1] == 0x07 &&
                protected_bytes[i * (B_SIZE * 2 + 1) + B_SIZE * 2] == 0xD5,
                "padded readback restores each row without changing its padding");
    puts("color surface alias validity verified");
    return 1;
}

static int test_pipeline_16bit(void)
{
    uint32_t color = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    BruteforceD3D11PipelineStats stats;

    REQUIRE(color, "allocate 16-bit readback fixture");
    surface(color, B_SIZE, 0);
    method(0x0208, 0x123);
    method(0x020C, B_SIZE * 2);
    clear(0xF0, 0xFF112233u, 0);
    REQUIRE(bruteforce_d3d11_test_readback(color) &&
            bruteforce_d3d11_test_pipeline(color, 0, &stats),
            "read back a 16-bit surface");
    REQUIRE(stats.readbacks == 1 && stats.coherent == 0 && !stats.guest_exact,
            "16-bit conversion is never assumed byte-identical");
    puts("16-bit readback retained");
    return 1;
}

static int test_pipeline_queue(const char *mode, const char *path)
{
    uint32_t color = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    BruteforceD3D11PipelineStats stats;
    FILE *marker = fopen(path, "wb");
    unsigned i;

    REQUIRE(color && marker, "initialize GPU queue fixture");
    REQUIRE(fwrite("pending", 1, 7, marker) == 7 && fflush(marker) == 0,
            "write pending queue marker");
    surface(color, B_SIZE, 0);
    if (strstr(mode, "queue-query"))
        bruteforce_d3d11_test_fail("queue-query", 1);
    else if (strstr(mode, "queue-wait"))
        bruteforce_d3d11_test_fail("queue-wait", 1);
    else if (strstr(mode, "queue-device"))
        bruteforce_d3d11_test_fail("queue-device", 1);
    else
        bruteforce_d3d11_test_pending_work(5);
    for (i = 0; i < 400; ++i)
        clear(0xF0, 0xFF000000u | i, 0);
    REQUIRE(bruteforce_d3d11_test_pipeline(color, 0, &stats), "inspect bounded queue");
    REQUIRE(stats.work_submitted >= 3 && stats.work_peak == 2 &&
            stats.work_queued <= 2 && stats.work_operations <= 128 &&
            stats.work_waits >= 2 && stats.injected_pending == 5,
            "long pre-flip work is checkpointed and backpressured");
    bruteforce_d3d11_test_finish_work();
    REQUIRE(bruteforce_d3d11_test_pipeline(color, 0, &stats) &&
            stats.work_queued == 0 && stats.work_operations == 0,
            "finish retires every submitted batch");
    REQUIRE(bruteforce_d3d11_test_readback(color) &&
            ((uint32_t *)guest(color))[0] == (0xFF000000u | 399u),
            "bounded work preserves the final guest-visible clear");
    REQUIRE(fwrite(" completed", 1, 10, marker) == 10 && fclose(marker) == 0,
            "write completed queue marker");
    puts("bounded GPU queue verified");
    return 1;
}

static int test_pipeline_readback_failure(const char *mode, const char *path)
{
    uint32_t color = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    FILE *marker = fopen(path, "wb");
    DWORD old;

    REQUIRE(color && marker, "initialize failed readback fixture");
    REQUIRE(fwrite("pending", 1, 7, marker) == 7 && fflush(marker) == 0,
            "write pending readback marker");
    surface(color, B_SIZE, 0);
    clear(0xF0, 0xFF112233u, 0);
    screen_quad(0xFF40A020u);
    if (strstr(mode, "failure-guard"))
        REQUIRE(VirtualProtect(guest(color), 4096, PAGE_READWRITE | PAGE_GUARD, &old),
                "guard the tracked flip output");
    else if (strstr(mode, "failure-readonly"))
        REQUIRE(VirtualProtect(guest(color), 4096, PAGE_READONLY, &old),
                "reprotect the tracked flip output");
    else if (strstr(mode, "failure-race"))
        bruteforce_d3d11_test_fail("guest-change-readback", 1);
    else
        bruteforce_d3d11_test_fail(strstr(mode, "loss") ? "readback-loss" : "staging-texture", 1);
    flip();
    REQUIRE(fwrite(" completed", 1, 10, marker) == 10 && fclose(marker) == 0,
            "write completed readback marker");
    return 1;
}

static int test_pipeline_state_failure(const char *mode, const char *path)
{
    static const Pos full[4] = {{0, 0, 1, 1}, {64, 0, 1, 1},
                                {64, 64, 1, 1}, {0, 64, 1, 1}};
    static const uint32_t white[4] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    static const float uv[4][2] = {{0, 0}, {0, 0}, {0, 0}, {0, 0}};
    uint32_t color = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t depth = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t vb = xbox_ContiguousAlloc(0x1000, 4096);
    uint32_t texture = 0;
    FILE *marker = fopen(path, "wb");
    const char *failure = strstr(mode, "blend-state") ? "blend-state" :
                          strstr(mode, "sampler-state") ? "sampler-state" : "depth-state";

    REQUIRE(color && depth && vb && marker, "initialize failed draw state fixture");
    REQUIRE(fwrite("pending", 1, 7, marker) == 7 && fflush(marker) == 0,
            "write pending draw state marker");
    identity_matrix();
    surface(color, B_SIZE, depth);
    clear(0xF3, 0xFF112233u, 0x12345678u);
    if (strstr(mode, "sampler-state")) {
        texture = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
        REQUIRE(texture, "allocate sampler-state texture");
        memset(guest(texture), 0xFF, B_SIZE * B_SIZE * 4);
        texture_linear(texture, B_SIZE);
        if (strstr(mode, "base")) {
            memcpy(guest(vb + 0x800), uv, sizeof uv);
            method(0x1744, vb + 0x800 - XBOX_CONTIG_BASE);
            method(0x1784, 0x0822);
        }
    }
    if (!strstr(mode, "base"))
        combiners(texture != 0);
    if (strstr(mode, "vsh"))
        load_program();
    bruteforce_d3d11_test_fail(failure, 1);
    if (strstr(mode, "base"))
        screen_quad(0xFFFFFFFFu);
    else
        draw(8, full, white, uv, 4, vb);
    REQUIRE(fwrite(" completed", 1, 10, marker) == 10 && fclose(marker) == 0,
            "write completed draw state marker");
    return 1;
}

static int test_pipeline_producer_failure(const char *mode, const char *path)
{
    uint32_t color = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    HWND window;
    FILE *marker = fopen(path, "wb");
    const char *failure = strstr(mode, "release") ? "shared-producer-release" :
                          strstr(mode, "loss") ? "shared-producer-loss" :
                                                "shared-producer-acquire";

    REQUIRE(color && marker && _putenv_s("RECOMP_PRESENT_VSYNC", "0") == 0,
            "initialize shared producer failure fixture");
    REQUIRE(fwrite("pending", 1, 7, marker) == 7 && fflush(marker) == 0,
            "write pending shared producer marker");
    window = CreateWindowExA(0, "STATIC", "pipeline producer fixture", WS_POPUP,
                             0, 0, 640, 480, NULL, NULL, GetModuleHandleA(NULL), NULL);
    REQUIRE(window && gpu_present_init(window, B_SIZE, B_SIZE),
            "initialize hidden D3D11 presenter");
    surface(color, B_SIZE, 0);
    clear(0xF0, 0xFF112233u, 0);
    bruteforce_d3d11_test_fail(failure, 1);
    REQUIRE(bruteforce_d3d11_test_readback(color), "read back shared producer frame");
    REQUIRE(fwrite(" completed", 1, 10, marker) == 10 && fclose(marker) == 0,
            "write completed shared producer marker");
    return 1;
}

static int test_pipeline_stencil(int program)
{
    static const Pos full[4] = {{0, 0, 1, 1}, {64, 0, 1, 1},
                                 {64, 64, 1, 1}, {0, 64, 1, 1}};
    static const uint32_t white[4] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    static const float uv[4][2] = {{0, 0}, {0, 0}, {0, 0}, {0, 0}};
    uint32_t color = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t depth = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 8, 4096);
    uint32_t vb = xbox_ContiguousAlloc(0x1000, 4096);
    BruteforceD3D11PipelineStats before, after;
    Nv2aTexture texture, bad;
    unsigned levels;
    int ambiguous;

    REQUIRE(color && depth && vb, "allocate packed revision fixture");
    identity_matrix();
    surface(color, B_SIZE, depth);
    clear(0xF3, 0xFF000000u, 0xABCDEF12u);
    texture_packed_depth(depth, B_SIZE, B_SIZE, B_SIZE * 4);
    memset(&texture, 0, sizeof texture);
    texture.offset = depth;
    texture.width = texture.height = B_SIZE;
    texture.pitch = B_SIZE * 4;
    texture.color = 0x41;
    texture.levels = 1;
    REQUIRE(bruteforce_d3d11_test_texture(&texture, 0, 0, &levels) &&
            bruteforce_d3d11_test_pipeline(color, depth, &before) &&
            before.packed_valid && before.packed_revision == before.depth_revision,
            "first packed alias conversion");

    method(0x030C, 0);
    method(0x035C, 0);
    method(0x032C, 0);
    clear(0xF0, 0xFF000000u, 0);
    screen_quad(0xFFFFFFFFu);
    REQUIRE(bruteforce_d3d11_test_pipeline(color, depth, &after) &&
            after.depth_revision == before.depth_revision,
            "color clear and base draw do not write depth or stencil");

    if (program)
        load_program();
    combiners(0);
    method(0x032C, 1);
    method(0x0360, 0);
    method(0x0364, 0x207);
    method(0x0368, 0x33);
    method(0x036C, 0xFF);
    method(0x0370, 0x1E01);
    method(0x0374, 0x1E01);
    method(0x0378, 0x1E01);
    draw(8, full, white, uv, 4, vb);
    method(0x0360, 0xFF);
    method(0x0378, 0x1E00);
    draw(8, full, white, uv, 4, vb);
    REQUIRE(bruteforce_d3d11_test_pipeline(color, depth, &after) &&
            after.depth_revision == before.depth_revision,
            "zero stencil mask and unreachable operations are read-only");
    REQUIRE(bruteforce_d3d11_test_texture(&texture, 0, 0, &levels) &&
            bruteforce_d3d11_test_pipeline(color, depth, &after) &&
            after.stencil_conversions == before.stencil_conversions,
            "read-only draws reuse the packed conversion");

    method(0x0378, 0x1E01);
    draw(8, full, white, uv, 4, vb);
    REQUIRE(bruteforce_d3d11_test_pipeline(color, depth, &after) &&
            after.depth_revision == before.depth_revision + 1,
            "stencil-writing draw advances revision");
    REQUIRE(bruteforce_d3d11_test_texture(&texture, 0, 0, &levels) &&
            bruteforce_d3d11_test_pipeline(color, depth, &before) &&
            before.stencil_conversions == after.stencil_conversions + 1,
            "stencil write regenerates packed pixels");
    method(0x032C, 0);
    method(0x035C, 1);
    draw(8, full, white, uv, 4, vb);
    REQUIRE(bruteforce_d3d11_test_pipeline(color, depth, &after) &&
            after.depth_revision == before.depth_revision + 1,
            "depth-writing draw advances revision");
    clear_rect(20, 20, 18, 19);
    clear(3, 0, 0);
    REQUIRE(bruteforce_d3d11_test_pipeline(color, depth, &before) &&
            before.depth_revision == after.depth_revision, "empty depth clear is read-only");
    clear_rect(0, 0, 31, 31);
    clear(2, 0, 0x00000044u);
    REQUIRE(bruteforce_d3d11_test_pipeline(color, depth, &after) &&
            after.depth_revision == before.depth_revision + 1,
            "partial stencil clear advances revision");

    bad = texture;
    bad.offset = depth + 4;
    REQUIRE(!bruteforce_d3d11_test_texture(&bad, 0, 0, &levels),
            "reject an alias beginning inside depth");
    bad.offset = depth - 4;
    REQUIRE(!bruteforce_d3d11_test_texture(&bad, 0, 0, &levels),
            "reject an alias beginning before depth");
    bad = texture;
    bad.offset = XBOX_TILED_BASE + (depth - XBOX_CONTIG_BASE) + 4;
    REQUIRE(!bruteforce_d3d11_test_texture(&bad, 0, 0, &levels),
            "reject partial overlap through the tiled aperture");
    bad.offset = depth - XBOX_CONTIG_BASE + 4;
    REQUIRE(!bruteforce_d3d11_test_texture(&bad, 0, 0, &levels),
            "reject partial overlap through a physical RAM name");
    bad = texture;
    bad.offset = XBOX_CONTIG_BASE - 1;
    REQUIRE(bruteforce_d3d11_test_depth_overlap(&bad, 0, &ambiguous) && ambiguous,
            "reject texture spans crossing into the contiguous aperture");
    REQUIRE(!bruteforce_d3d11_test_texture(&bad, 0, 0, &levels),
            "do not upload across the contiguous aperture boundary");
    bad.offset = XBOX_TILED_BASE - 1;
    REQUIRE(bruteforce_d3d11_test_depth_overlap(&bad, 0, &ambiguous) && ambiguous,
            "reject texture spans crossing into the tiled aperture");
    REQUIRE(!bruteforce_d3d11_test_texture(&bad, 0, 0, &levels),
            "do not upload across the tiled aperture boundary");
    bad = texture;
    bad.color = 0x06;
    REQUIRE(!bruteforce_d3d11_test_texture(&bad, 0, 0, &levels),
            "reject unsupported texture formats over GPU-owned depth");
    method(0x030C, 0);
    method(0x035C, 0);
    method(0x032C, 0);
    clear_rect(0, 0, 63, 63);
    clear(0xF0, 0xFFA55A22u, 0);
    texture_linear_stage(0, depth, B_SIZE, B_SIZE, B_SIZE * 4, 0x06);
    combiners(1);
    draw(8, full, white, uv, 4, vb);
    REQUIRE(bruteforce_d3d11_test_readback(color) &&
            ((uint32_t *)guest(color))[10 * B_SIZE + 10] == 0xFFA55A22u,
            "unsupported depth overlap rejects the draw rather than sampling a null texture");
    bad = texture;
    REQUIRE(!bruteforce_d3d11_test_texture(&bad, 1, 0, &levels),
            "reject a cube overlapping depth even if the stage register is not a cube");
    bad.offset = depth - 4;
    bad.pitch = 0;
    REQUIRE(!bruteforce_d3d11_test_texture(&bad, 0, 0, &levels),
            "reject an indeterminate overlapping layout");
    surface(color, B_SIZE, depth + 4096);
    clear_rect(0, 0, 63, 63);
    clear(3, 0, 0x12345678u);
    REQUIRE(!bruteforce_d3d11_test_pipeline(color, depth + 4096, &after) &&
            bruteforce_d3d11_test_texture(&texture, 0, 0, &levels),
            "reject a second overlapping depth owner without losing the first");
    puts("packed revision and overlap guards verified");
    return 1;
}

static int test_pipeline_scaled_depth_overlap(void)
{
    uint32_t color = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    uint32_t depth = xbox_ContiguousAlloc(B_SIZE * B_SIZE * 4, 4096);
    Nv2aTexture texture;
    int ambiguous;

    REQUIRE(color && depth, "allocate scaled depth overlap fixture");
    surface(color, B_SIZE, depth);
    clear(0xF3, 0xFF000000u, 0x12345678u);
    texture_packed_depth(depth, B_SIZE, B_SIZE, B_SIZE * 4);
    memset(&texture, 0, sizeof texture);
    texture.offset = depth;
    texture.width = texture.height = B_SIZE;
    texture.pitch = B_SIZE * 4;
    texture.color = 0x41;
    texture.levels = 1;
    REQUIRE(bruteforce_d3d11_test_depth_overlap(&texture, 0, &ambiguous) && !ambiguous,
            "detect exact scaled depth overlap");
    texture.offset = depth + 63 * B_SIZE * 4;
    texture.width = texture.height = 1;
    texture.pitch = 4;
    REQUIRE(bruteforce_d3d11_test_depth_overlap(&texture, 0, &ambiguous) && !ambiguous,
            "detect overlap in guest rows beyond the scaled physical height");
    texture.offset = XBOX_TILED_BASE + (depth - XBOX_CONTIG_BASE) + 63 * B_SIZE * 4;
    REQUIRE(bruteforce_d3d11_test_depth_overlap(&texture, 0, &ambiguous) && !ambiguous,
            "detect scaled tail overlap through the tiled aperture");
    puts("scaled depth guest-range overlap verified");
    return 1;
}

int main(int argc, char **argv)
{
    int perf_mode;

    SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS);
    if (argc != 4)
        return 2;
    if ((strstr(argv[2], "texture-lifetime") || strstr(argv[2], "color-alias") ||
         strstr(argv[2], "ownership-stencil")) &&
        _putenv_s("RECOMP_HEAP_RECLAIM", "1") != 0)
        return 1;
    perf_mode = strcmp(argv[2], "gpu-perf-counters") == 0;
    if (perf_mode &&
        (_putenv_s("BRUTEFORCE_PERF_COUNTERS", "1") != 0 ||
         !bruteforce_perf_counters_init()))
        return 1;
    if (_putenv_s("RECOMP_RASTER_THREADS", "4") != 0 || _putenv_s("RECOMP_SWIZZLED_RT", "1") != 0)
        return 1;
    if (!initialize(argv[1]))
        return 1;
    if (strcmp(argv[2], "scale-api-config") == 0)
        return test_scale_config() ? 0 : 1;
    if (strcmp(argv[2], "scale-api-upscale") == 0)
        return test_upscale_options() ? 0 : 1;
    if (strcmp(argv[2], "scale-api-stale") == 0)
        return test_scale_stale_update() ? 0 : 1;
    if (strncmp(argv[2], "scale-init-retry-", strlen("scale-init-retry-")) == 0)
        return test_scale_init_retry(argv[2]) ? 0 : 1;
    if (strncmp(argv[2], "device-", 7) == 0)
        return test_device_status(argv[2], argv[3]) ? 0 : 1;
    if (strncmp(argv[2], "mipmaps-", 8) == 0 ||
        strncmp(argv[2], "mip-p8-invalid-", 15) == 0) {
        if (_putenv_s("RECOMP_D3D11_WARP", strstr(argv[2], "hardware") ? "0" : "1") != 0 ||
            !bruteforce_d3d11_install() || !bruteforce_d3d11_test_initialize_device())
            return 1;
        return (strncmp(argv[2], "mipmaps-", 8) == 0 ?
                bruteforce_test_mipmaps() : bruteforce_test_mip_p8_invalid()) ? 0 : 1;
    }
    if (strncmp(argv[2], "textures-", 9) == 0)
        return bruteforce_test_textures(strstr(argv[2], "hardware") != NULL) ? 0 : 1;
    if (strncmp(argv[2], "guard", 5) == 0)
        return test_surface_guard(argv[3], strstr(argv[2], "invalid") != NULL) ? 0 : 1;
    if ((strstr(argv[2], "clip") || strstr(argv[2], "clear")) &&
        _putenv_s("RECOMP_WINDOW_CLIP", "1") != 0)
        return 1;
    if (strstr(argv[2], "vsh-cull") &&
        _putenv_s("RECOMP_CULL_FACE", strstr(argv[2], "cull-off") ? "0" : "1") != 0)
        return 1;
    if (strncmp(argv[2], "gpu", 3) == 0) {
        /* gpu-cpuvsh: programs transformed on the CPU, drawn on the GPU. */
        if (_putenv_s("RECOMP_D3D11_WARP", strstr(argv[2], "hardware") ? "0" : "1") != 0 ||
            (strstr(argv[2], "scale-invalid") &&
             _putenv_s("RECOMP_GPU_SCALE", "invalid") != 0) ||
            (strstr(argv[2], "scale2") &&
             _putenv_s("RECOMP_GPU_SCALE", "2") != 0) ||
            (strstr(argv[2], "scale05") &&
             _putenv_s("RECOMP_GPU_SCALE", "0.5") != 0) ||
            ((strstr(argv[2], "scale-txn-") || strstr(argv[2], "scale-query") ||
              strstr(argv[2], "scale-small") || strstr(argv[2], "scale-window") ||
              strstr(argv[2], "scale-publish-") || strstr(argv[2], "scale-diag")) &&
             _putenv_s("RECOMP_GPU_SCALE", "native") != 0) ||
            (strstr(argv[2], "scale-output-invalid") &&
             (_putenv_s("RECOMP_GPU_SCALE", "native") != 0 ||
              _putenv_s("RECOMP_GPU_OUTPUT", "100x100") != 0)) ||
            _putenv_s("RECOMP_GPU_VSH", strstr(argv[2], "cpuvsh") ? "0" : "1") != 0 ||
            _putenv_s("RECOMP_GPU_ZPASS", strstr(argv[2], "async") ? "async" : "sync") != 0 ||
            _putenv_s("RECOMP_GPU_TEX_DECODE", strstr(argv[2], "software-texture") ? "0" : "1") != 0 ||
            (strstr(argv[2], "depth") && !strstr(argv[2], "scale-txn-") &&
             _putenv_s("RECOMP_GPU_DEPTH_TEXTURE", strstr(argv[2], "invalid") ? "invalid" : "1") != 0) ||
            (strstr(argv[2], "stencil") &&
             _putenv_s("RECOMP_GPU_STENCIL_ALIAS", strstr(argv[2], "invalid") ? "invalid" : "1") != 0) ||
            (strstr(argv[2], "direct") &&
             _putenv_s("RECOMP_GPU_DIRECT_PRESENT",
                       strstr(argv[2], "invalid") ? "invalid" :
                       strstr(argv[2], "off") ? "0" : "1") != 0) ||
            (strstr(argv[2], "bc") && _putenv_s("RECOMP_GPU_TEXLOG", "1") != 0) ||
            _putenv_s("RECOMP_GPU_VSH_SYNC", "1") != 0 ||
            _putenv_s("RECOMP_GPU_VSH_VERIFY", "1") != 0 || !bruteforce_d3d11_install())
            return 1;
    } else if (strncmp(argv[2], "cpu", 3) != 0) {
        return 2;
    }
    if (strstr(argv[2], "fsr1-pixels"))
        return test_fsr1_pixels() ? 0 : 1;
    if (strstr(argv[2], "scale-txn-"))
        return test_scale_transaction(argv[2]) ? 0 : 1;
    if (strstr(argv[2], "scale-small"))
        return test_scale_small_change() ? 0 : 1;
    if (strstr(argv[2], "scale-diag"))
        return test_scale_upscale_diag() ? 0 : 1;
    if (strstr(argv[2], "scale-publish-"))
        return test_scale_publish_failure(argv[2]) ? 0 : 1;
    if (strstr(argv[2], "scale-window-fallback"))
        return test_scale_window_fallback() ? 0 : 1;
    if (strstr(argv[2], "scale-window"))
        return test_scale_window() ? 0 : 1;
    if (strstr(argv[2], "scale-query"))
        return test_scale_query() ? 0 : 1;
    if (strstr(argv[2], "pipeline-clean"))
        return test_pipeline_clean(argv[3]) ? 0 : 1;
    if (strstr(argv[2], "shader-diag-event"))
        bruteforce_d3d11_test_fail("vsh-event", 1);
    if (strstr(argv[2], "color-alias"))
        return test_color_texture_aliases() && test_color_region_alias() ? 0 : 1;
    if (strstr(argv[2], "texture-lifetime")) {
        int strict = getenv("RECOMP_GPU_TEXTURE_BOUNDS") &&
                     strcmp(getenv("RECOMP_GPU_TEXTURE_BOUNDS"), "1") == 0;
        return bruteforce_d3d11_test_initialize_device() &&
               bruteforce_test_texture_lifetime(strict) ? 0 : 1;
    }
    if (strstr(argv[2], "pipeline-coherence"))
        return test_pipeline_guest_coherence(argv[2]) ? 0 : 1;
    if (strstr(argv[2], "pipeline-16bit"))
        return test_pipeline_16bit() ? 0 : 1;
    if (strstr(argv[2], "pipeline-queue"))
        return test_pipeline_queue(argv[2], argv[3]) ? 0 : 1;
    if (strstr(argv[2], "pipeline-readback-failure") ||
        strstr(argv[2], "pipeline-readback-loss"))
        return test_pipeline_readback_failure(argv[2], argv[3]) ? 0 : 1;
    if (strstr(argv[2], "pipeline-depth-state") ||
        strstr(argv[2], "pipeline-blend-state") ||
        strstr(argv[2], "pipeline-sampler-state"))
        return test_pipeline_state_failure(argv[2], argv[3]) ? 0 : 1;
    if (strstr(argv[2], "pipeline-producer"))
        return test_pipeline_producer_failure(argv[2], argv[3]) ? 0 : 1;
    if (strstr(argv[2], "pipeline-scaled-z-overlap"))
        return test_pipeline_scaled_depth_overlap() ? 0 : 1;
    if (strstr(argv[2], "ownership-stencil"))
        return scene_depth_ownership(argv[3], strstr(argv[2], "vsh") != NULL,
                                     strstr(argv[2], "depth") != NULL) ? 0 : 1;
    if (strstr(argv[2], "pipeline-stencil"))
        return test_pipeline_stencil(strstr(argv[2], "vsh") != NULL) ? 0 : 1;
    if (strcmp(argv[2], "gpu-cache-keys") == 0)
        return bruteforce_test_shader_cache_keys() ? 0 : 1;
    if (strncmp(argv[2], "gpu-cache-temp-", 15) == 0)
        return bruteforce_test_shader_cache_temp_collision(strstr(argv[2], "exhausted") != NULL)
                   ? 0 : 1;
    if (strncmp(argv[2], "gpu-cache-publish-", 18) == 0)
        return bruteforce_test_shader_cache_publication(strstr(argv[2], "readonly") != NULL,
                                                        strstr(argv[2], "different") != NULL,
                                                        strstr(argv[2], "corrupt") != NULL) ? 0 : 1;
    if (strcmp(argv[2], "gpu-texture-index") == 0)
        return bruteforce_d3d11_test_texture_index() ? 0 : 1;
    if (perf_mode)
        return scene_perf_counters(argv[3]) ? 0 : 1;
    if (strstr(argv[2], "vsh-packed") ?
        !scene_vsh_packed(argv[3], strstr(argv[2], "short3") != NULL,
                          strstr(argv[2], "ubyte4") != NULL) :
        strstr(argv[2], "vsh-relative") ? !scene_vsh_relative(argv[3]) :
        strstr(argv[2], "vsh-cull") ? !scene_vsh_culling(argv[3]) :
        strstr(argv[2], "p8-bad-range") ?
        !scene_p8_bad_range(argv[2]) :
        strstr(argv[2], "p8-reprotect") ?
        !scene_p8_reprotect(strstr(argv[2], "palette") != NULL,
                            strstr(argv[2], "stage1") ? 1u : 0u) :
        strstr(argv[2], "p8-rewrite") ?
        !scene_p8_rewrite(argv[3], strstr(argv[2], "invalid-index") != NULL,
                          strstr(argv[2], "shrink") != NULL,
                          strstr(argv[2], "stage1") ? 1u : 0u) :
        strstr(argv[2], "p8") ?
        !scene_short_palettes(argv[3], strstr(argv[2], "invalid-index") != NULL,
                              strstr(argv[2], "short-allocation") != NULL,
                              strstr(argv[2], "stage1") ? 1u : 0u) :
        strstr(argv[2], "unsupported-cache") ? !scene_unsupported_cache(argv[3]) :
        strstr(argv[2], "failed-upload-cache") ? !scene_failed_upload_cache(argv[3]) :
        strstr(argv[2], "cache-rewrite") ? !scene_cache_rewrite(argv[3]) :
        strstr(argv[2], "cpu-frame") ?
        !scene_cpu_frame(argv[3], strstr(argv[2], "overlay") != NULL) :
        strstr(argv[2], "near-hud") ? !scene_hud_near(argv[3]) :
        strstr(argv[2], "wplane") ? !scene_wplane(argv[3]) :
        strstr(argv[2], "clear") ? !scene_clear_rect(argv[3], strstr(argv[2], "vsh") != NULL,
                                                     strstr(argv[2], "vertical") != NULL) :
        strstr(argv[2], "clip") ? !scene_window_clip(argv[3], strstr(argv[2], "vsh") != NULL) :
        strstr(argv[2], "glare") ? !scene_glare_threshold(argv[3], strstr(argv[2], "vsh") != NULL) :
        strstr(argv[2], "stencil-color") ?
        !scene_stencil_color_texture(argv[3], strstr(argv[2], "vsh") != NULL) :
        strstr(argv[2], "stencil") ? !scene_stencil_texture(
            argv[3], strstr(argv[2], "vsh") != NULL, strstr(argv[2], "mip-probe") != NULL) :
        strstr(argv[2], "depth") ? !scene_depth_texture(argv[3], strstr(argv[2], "vsh") != NULL) :
        strstr(argv[2], "mip-cube") ? !scene_mip_cube(argv[3]) :
        strstr(argv[2], "mip-scene") ? !scene_mipmaps(argv[3]) :
        strstr(argv[2], "bc") ? !scene_bc(argv[3]) :
        !scene(argv[3], strstr(argv[2], "vsh") != NULL, strncmp(argv[2], "gpu", 3) == 0))
        return 1;
    puts("scene drawn");
    return 0;
}
