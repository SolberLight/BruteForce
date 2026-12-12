#include <windows.h>
#include <math.h>
#include <process.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kernel.h"
#include "nv2a_backend.h"
#include "xbox_memory_layout.h"
#include "gpu/vulkan_backend.h"
#include "gpu/vulkan_present.h"
#include "video/gpu_present.h"
#include "video/present_provider.h"
#include "gpu/render_scale.h"

typedef void (*recomp_func_t)(void);
recomp_func_t recomp_lookup(uint32_t va) { (void)va; return NULL; }
recomp_func_t recomp_lookup_manual(uint32_t va) { (void)va; return NULL; }
extern void nv2a_pb_exec_method(uint32_t subch, uint32_t method, uint32_t param);
extern void nv2a_pb_exec_poll(void);

#define CHECK(condition, message) do { \
    if (!(condition)) { \
        fprintf(stderr, "FAIL: %s\n", message); \
        return 0; \
    } \
} while (0)

static int initialize_memory(const char *path)
{
    FILE *file = fopen(path, "rb");
    unsigned char *image;
    long length;
    int result;
    CHECK(file != NULL, "open synthetic XBE");
    CHECK(fseek(file, 0, SEEK_END) == 0 && (length = ftell(file)) > 0 &&
          fseek(file, 0, SEEK_SET) == 0, "size synthetic XBE");
    image = malloc((size_t)length);
    CHECK(image != NULL, "allocate synthetic XBE");
    CHECK(fread(image, 1, (size_t)length, file) == (size_t)length,
          "read synthetic XBE");
    CHECK(fclose(file) == 0, "close synthetic XBE");
    result = xbox_MemoryLayoutInit(image, (size_t)length);
    free(image);
    CHECK(result, "initialize guest memory");
    return 1;
}

static Nv2aRenderState default_state(void)
{
    Nv2aRenderState state;
    memset(&state, 0, sizeof state);
    state.blend_src = 1;
    state.blend_dst = 0;
    state.blend_eq = 0x8006;
    state.alpha_func = 0x207;
    state.depth_func = 0x207;
    state.color_mask = 0x01010101;
    state.cull_face = 0x405;
    state.front_face = 0x900;
    state.stencil_func = 0x207;
    state.stencil_func_mask = 0xFF;
    state.stencil_write_mask = 0xFF;
    state.stencil_fail = 0x1E00;
    state.stencil_zfail = 0x1E00;
    state.stencil_zpass = 0x1E00;
    return state;
}

static int run_render_test(void)
{
    const uint32_t color_va = XBOX_CONTIG_BASE + 0x20000;
    const uint32_t color16_va = XBOX_CONTIG_BASE + 0x21000;
    const uint32_t depth_va = XBOX_CONTIG_BASE + 0x22000;
    const uint32_t texture_va = XBOX_CONTIG_BASE + 0x23000;
    const uint32_t texture1_va = XBOX_CONTIG_BASE + 0x24000;
    const uint32_t alias_target_va = XBOX_CONTIG_BASE + 0x25000;
    const uint32_t cube_va = XBOX_CONTIG_BASE + 0x26000;
    const uint32_t mip_va = XBOX_CONTIG_BASE + 0x27000;
    Nv2aSurface surface;
    Nv2aSurface surface16;
    Nv2aSurface alias_target;
    Nv2aRenderState state = default_state();
    Nv2aVertex vertices[3];
    Nv2aVertex quad[6];
    Nv2aTexture texture;
    Nv2aTexture mip_texture;
    Nv2aTexture cube_mip_texture;
    Nv2aTexture alias_texture;
    Nv2aBatch batch;
    Nv2aXVertex xquad[6];
    Nv2aXBatch xbatch;
    Nv2aXVsBatch vsh_batch;
    Nv2aXVsOut vsh_output[3];
    Nv2aCombiner combiner;
    uint32_t vsh_program[2][4] = {
        { 0, (1u << 21) | 0x1Bu | (3u << 9), 2u << 26,
          (0xFu << 12) | (1u << 11) | (3u << 3) },
        { 0, (1u << 21) | 0x1Bu, 2u << 26,
          (0xFu << 12) | (1u << 11) | 1u },
    };
    float vsh_constants[192][4];
    float vsh_inputs[3 * 2 * 4];
    uint32_t vsh_indices[3] = { 0, 1, 2 };
    union { uint32_t bits; float value; } nonfinite = { 0x7FC00000u };
    uint32_t *pixels = (uint32_t *)((uintptr_t)color_va + xbox_GetMemoryOffset());
    uint16_t *pixels16 = (uint16_t *)((uintptr_t)color16_va + xbox_GetMemoryOffset());
    uint32_t *texture_pixel = (uint32_t *)((uintptr_t)texture_va + xbox_GetMemoryOffset());
    uint32_t *texture1_pixel =
        (uint32_t *)((uintptr_t)texture1_va + xbox_GetMemoryOffset());
    uint8_t *cube_bytes =
        (uint8_t *)((uintptr_t)cube_va + xbox_GetMemoryOffset());
    uint32_t *mip_pixels =
        (uint32_t *)((uintptr_t)mip_va + xbox_GetMemoryOffset());
    uint32_t *alias_pixels =
        (uint32_t *)((uintptr_t)alias_target_va + xbox_GetMemoryOffset());
    uint8_t *texture_index = (uint8_t *)texture_pixel;
    uint32_t *palette =
        (uint32_t *)((uintptr_t)(texture_va + 0x1000) + xbox_GetMemoryOffset());
    uint64_t texture_hits;
    uint64_t texture_uploads;
    uint64_t texture_rewrites;
    uint64_t draws_before;
    uint64_t draws_after;
    uint64_t submissions_before;
    uint64_t submissions_after;
    uint64_t max_batch_operations;
    unsigned i;

    memset(&surface, 0, sizeof surface);
    surface.color_va = color_va;
    surface.width = 4;
    surface.height = 4;
    surface.pitch = 16;
    surface.bytes_per_pixel = 4;
    surface.aa_sx = surface.aa_sy = 1;
    memset(pixels, 0, 64);
    bruteforce_vulkan_test_submission_stats(
        NULL, &submissions_before, NULL);
    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF336699, 0);
    CHECK(bruteforce_vulkan_test_readback(color_va), "read back clear");
    bruteforce_vulkan_test_submission_stats(
        NULL, &submissions_after, NULL);
    CHECK(submissions_after - submissions_before == 1,
          "mirrored full-clear readback still waits for submitted GPU work");
    for (i = 0; i < 16; ++i)
        CHECK(pixels[i] == 0xFF336699, "full color clear matches");

    for (i = 0; i < 16; ++i)
        pixels[i] = 0xFF112233;
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "preserve a CPU-written tracked color surface");
    for (i = 0; i < 16; ++i)
        CHECK(pixels[i] == 0xFF112233,
              "CPU-written tracked color surface remains guest-visible");

    bruteforce_vulkan_test_clear(&surface, &state, 0x40, 0xFF0000CC, 0);
    for (i = 0; i < 16; ++i)
        pixels[i] = 0xFF445566;
    CHECK(bruteforce_vulkan_test_readback(color_va), "read back partial clear");
    for (i = 0; i < 16; ++i)
        CHECK(pixels[i] == 0xFF1122CC,
              "GPU frame wins a conflicting guest surface write");
    memset(&alias_texture, 0, sizeof alias_texture);
    alias_texture.offset = color_va;
    alias_texture.width = alias_texture.height = 4;
    alias_texture.pitch = 16;
    alias_texture.color = 0x12;
    alias_texture.addr_u = alias_texture.addr_v = 3;
    alias_texture.levels = 2;
    alias_texture.filter = (3u << 16) | (1u << 24);
    CHECK(bruteforce_vulkan_test_texture_aliases_surface(&alias_texture),
          "tracked render-target texture alias is detected");

    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF000000, 0);
    memset(vertices, 0, sizeof vertices);
    vertices[0].x = 0.0f; vertices[0].y = 0.0f;
    vertices[1].x = 4.0f; vertices[1].y = 0.0f;
    vertices[2].x = 0.0f; vertices[2].y = 4.0f;
    for (i = 0; i < 3; ++i) {
        vertices[i].rhw = 1.0f;
        vertices[i].diffuse = 0xFFFF0000;
    }
    memset(&batch, 0, sizeof batch);
    batch.vertices = vertices;
    batch.count = 3;
    batch.state = &state;

    memset(&alias_target, 0, sizeof alias_target);
    alias_target.color_va = alias_target_va;
    alias_target.width = 4;
    alias_target.height = 4;
    alias_target.pitch = 16;
    alias_target.bytes_per_pixel = 4;
    alias_target.aa_sx = alias_target.aa_sy = 1;
    memset(alias_pixels, 0, 64);
    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF00FF00, 0);
    batch.texture = &alias_texture;
    for (i = 0; i < 3; ++i)
        vertices[i].diffuse = 0xFFFFFFFF;
    bruteforce_vulkan_test_draw(&alias_target, &batch);
    CHECK(bruteforce_vulkan_test_readback(alias_target_va),
          "read back render-to-texture alias");
    CHECK(alias_pixels[0] == 0xFF00FF00,
          "tracked color surface samples level zero without guest readback");
    alias_texture.offset = color_va + surface.pitch;
    alias_texture.width = alias_texture.height = 2;
    CHECK(bruteforce_vulkan_test_texture_aliases_surface(&alias_texture),
          "tracked render-target subregion alias is detected");
    bruteforce_vulkan_test_clear(&alias_target, &state, 0xF0, 0xFF000000, 0);
    bruteforce_vulkan_test_draw(&alias_target, &batch);
    CHECK(bruteforce_vulkan_test_readback(alias_target_va),
          "read back render-to-texture subregion");
    CHECK(alias_pixels[0] == 0xFF00FF00,
          "tracked color subregion samples through an ordered copy");
    alias_texture.offset = color_va;
    alias_texture.width = alias_texture.height = 4;
    bruteforce_vulkan_test_draw(&surface, &batch);
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back self-sampled render target");
    CHECK(pixels[0] == 0xFF00FF00,
          "bound render target samples through an ordered copy");

    batch.texture = NULL;
    for (i = 0; i < 3; ++i)
        vertices[i].diffuse = 0xFFFF0000;
    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF000000, 0);
    bruteforce_vulkan_test_draw(&surface, &batch);
    CHECK(bruteforce_vulkan_test_readback(color_va), "read back triangle");
    CHECK(pixels[0] == 0xFFFF0000, "triangle reaches the top-left pixel");
    CHECK(pixels[15] == 0xFF000000, "triangle preserves the opposite corner");

    memset(&surface.window_clip, 0, sizeof surface.window_clip);
    nv2a_window_clip_write(&surface.window_clip, 0, 0, 0);
    nv2a_window_clip_write(&surface.window_clip, 1, 0, 0);
    nv2a_window_clip_write(&surface.window_clip, 0, 1, 0x00010001);
    nv2a_window_clip_write(&surface.window_clip, 1, 1, 0);
    surface.window_clip_enabled = 1;
    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF112233, 0);
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back clear while window clipping is enabled");
    CHECK(pixels[15] == 0xFF112233,
          "window clipping does not affect color clears");
    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF000000, 0);
    bruteforce_vulkan_test_draw(&surface, &batch);
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back inclusive base window clip");
    CHECK(pixels[0] == 0xFFFF0000 && pixels[1] == 0xFFFF0000 &&
          pixels[2] == 0xFF000000,
          "inclusive base window clip unions all programmed rectangles");

    surface.window_clip.exclusive = 1;
    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF000000, 0);
    bruteforce_vulkan_test_draw(&surface, &batch);
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back exclusive base window clip");
    CHECK(pixels[0] == 0xFF000000 && pixels[1] == 0xFF000000 &&
          pixels[2] == 0xFFFF0000,
          "exclusive base window clip inverts the rectangle union");

    memset(&surface.window_clip, 0, sizeof surface.window_clip);
    nv2a_window_clip_write(&surface.window_clip, 0, 0, 0);
    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF000000, 0);
    bruteforce_vulkan_test_draw(&surface, &batch);
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back incomplete-axis base window clip");
    CHECK(pixels[0] == 0xFFFF0000 && pixels[2] == 0xFFFF0000,
          "incomplete-axis window clip allows the ordinary draw");

    memset(&surface.window_clip, 0, sizeof surface.window_clip);
    nv2a_window_clip_write(&surface.window_clip, 0, 0, 0);
    nv2a_window_clip_write(&surface.window_clip, 1, 0, 0);
    surface.aa_sx = surface.aa_sy = 2;
    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF000000, 0);
    bruteforce_vulkan_test_draw(&surface, &batch);
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back antialiased base window clip");
    CHECK(pixels[0] == 0xFFFF0000 && pixels[1] == 0xFFFF0000 &&
          pixels[5] == 0xFFFF0000 && pixels[2] == 0xFF000000,
          "window clip expands inclusive bounds for antialiased pixels");
    surface.aa_sx = surface.aa_sy = 1;
    surface.window_clip_enabled = 0;
    memset(&surface.window_clip, 0, sizeof surface.window_clip);

    memset(&vsh_batch, 0, sizeof vsh_batch);
    memset(vsh_constants, 0, sizeof vsh_constants);
    memset(vsh_inputs, 0, sizeof vsh_inputs);
    for (i = 0; i < 3; ++i) {
        static const float positions[3][4] = {
            { 0.0f, 0.0f, 0.0f, 1.0f },
            { 4.0f, 0.0f, 0.0f, 1.0f },
            { 0.0f, 4.0f, 0.0f, 1.0f },
        };
        memcpy(&vsh_inputs[i * 8], positions[i], sizeof positions[i]);
        vsh_inputs[i * 8 + 4] = 1.0f;
        vsh_inputs[i * 8 + 6] = 1.0f;
        vsh_inputs[i * 8 + 7] = 1.0f;
    }
    vsh_batch.xb.state = &state;
    vsh_batch.program = vsh_program;
    vsh_batch.ninstr = 2;
    vsh_batch.consts = vsh_constants;
    vsh_batch.inputs = vsh_inputs;
    vsh_batch.input_mask = (1u << 0) | (1u << 3);
    vsh_batch.ninputs = 2;
    vsh_batch.nverts = 3;
    vsh_batch.indices = vsh_indices;
    vsh_batch.nindices = 3;
    vsh_batch.aa[0] = vsh_batch.aa[1] = 1.0f;
    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF000000, 0);
    CHECK(bruteforce_vulkan_test_draw_vsh(&surface, &vsh_batch),
          "accept gathered-input vertex program");
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back vertex-program triangle");
    CHECK(pixels[0] == 0xFFFF00FF,
          "vertex program transforms position and diffuse color");
    CHECK(pixels[15] == 0xFF000000,
          "vertex-program triangle preserves the opposite corner");
    CHECK(bruteforce_vulkan_test_vsh_readback(vsh_output, 3),
          "read back vertex-program outputs");
    for (i = 0; i < 3; ++i) {
        CHECK(vsh_output[i].pos[0] == vsh_inputs[i * 8] &&
              vsh_output[i].pos[1] == vsh_inputs[i * 8 + 1] &&
              vsh_output[i].pos[2] == 0.0f &&
              vsh_output[i].pos[3] == 1.0f,
              "vertex-program readback preserves surface position");
        CHECK(vsh_output[i].d0[0] == 1.0f &&
              vsh_output[i].d0[1] == 0.0f &&
              vsh_output[i].d0[2] == 1.0f &&
              vsh_output[i].d0[3] == 1.0f,
              "vertex-program readback preserves diffuse color");
    }

    memset(&surface.window_clip, 0, sizeof surface.window_clip);
    nv2a_window_clip_write(&surface.window_clip, 0, 0, 0);
    nv2a_window_clip_write(&surface.window_clip, 1, 0, 0);
    surface.window_clip_enabled = 1;
    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF000000, 0);
    CHECK(bruteforce_vulkan_test_draw_vsh(&surface, &vsh_batch),
          "accept window-clipped vertex-program triangle");
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back window-clipped vertex-program triangle");
    CHECK(pixels[0] == 0xFFFF00FF && pixels[1] == 0xFF000000,
          "GPU vertex-program draws honor the Vulkan window clip");
    surface.window_clip_enabled = 0;
    memset(&surface.window_clip, 0, sizeof surface.window_clip);

    state.cull_enable = 1;
    state.cull_face = 0x408;
    vsh_batch.xb.cull = 1;
    CHECK(bruteforce_vulkan_test_draw_vsh(&surface, &vsh_batch),
          "accept fully culled vertex-program batch");
    CHECK(!bruteforce_vulkan_test_vsh_readback(vsh_output, 3),
          "fully culled batch has no stale verification output");
    state.cull_enable = 0;
    state.cull_face = 0x405;
    vsh_batch.xb.cull = 0;

    vsh_inputs[0] = nonfinite.value;
    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF000000, 0);
    CHECK(bruteforce_vulkan_test_draw_vsh(&surface, &vsh_batch),
          "accept non-finite vertex-program triangle");
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back rejected non-finite triangle");
    for (i = 0; i < 16; ++i)
        CHECK(pixels[i] == 0xFF000000,
              "non-finite vertex rejects its whole primitive");
    vsh_inputs[0] = 0.0f;

    *texture_pixel = 0xFF00FF00;
    memset(&texture, 0, sizeof texture);
    texture.offset = texture_va;
    texture.width = texture.height = 1;
    texture.pitch = 4;
    texture.color = 0x12;
    texture.addr_u = texture.addr_v = 3;
    texture.levels = 1;
    texture.filter = (1u << 16) | (1u << 24);
    batch.texture = &texture;
    for (i = 0; i < 3; ++i)
        vertices[i].diffuse = 0xFFFFFFFF;
    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF000000, 0);
    bruteforce_vulkan_test_draw(&surface, &batch);
    CHECK(bruteforce_vulkan_test_readback(color_va), "read back textured triangle");
    CHECK(pixels[0] == 0xFF00FF00, "decoded texture modulates diffuse color");
    bruteforce_vulkan_test_texture_cache_stats(
        &texture_hits, &texture_uploads, &texture_rewrites);
    CHECK(texture_hits == 0 && texture_uploads == 1 && texture_rewrites == 0,
          "first texture use uploads one exact snapshot");

    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF000000, 0);
    bruteforce_vulkan_test_draw(&surface, &batch);
    CHECK(bruteforce_vulkan_test_readback(color_va), "read back cached texture");
    bruteforce_vulkan_test_texture_cache_stats(
        &texture_hits, &texture_uploads, &texture_rewrites);
    CHECK(texture_hits == 1 && texture_uploads == 1 && texture_rewrites == 0,
          "unchanged texture reuses the cached Vulkan image");

    *texture_pixel = 0xFF0000FF;
    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF000000, 0);
    bruteforce_vulkan_test_draw(&surface, &batch);
    CHECK(bruteforce_vulkan_test_readback(color_va), "read back rewritten texture");
    CHECK(pixels[0] == 0xFF0000FF, "texture rewrite invalidates the cached image");
    bruteforce_vulkan_test_texture_cache_stats(
        &texture_hits, &texture_uploads, &texture_rewrites);
    CHECK(texture_hits == 1 && texture_uploads == 2 && texture_rewrites == 1,
          "texture rewrite replaces one cached upload");

    memset(palette, 0, 32 * sizeof *palette);
    *texture_index = 0;
    palette[0] = 0xFFFFFF00;
    texture.color = 0x0B;
    texture.pitch = 0;
    texture.palette = texture_va + 0x1000;
    texture.palette_entries = 32;
    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF000000, 0);
    bruteforce_vulkan_test_draw(&surface, &batch);
    CHECK(bruteforce_vulkan_test_readback(color_va), "read back P8 texture");
    CHECK(pixels[0] == 0xFFFFFF00, "P8 texture uses its checked palette snapshot");
    palette[0] = 0xFF00FFFF;
    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF000000, 0);
    bruteforce_vulkan_test_draw(&surface, &batch);
    CHECK(bruteforce_vulkan_test_readback(color_va), "read back rewritten P8 palette");
    CHECK(pixels[0] == 0xFF00FFFF, "palette rewrite invalidates the cached image");
    bruteforce_vulkan_test_texture_cache_stats(
        &texture_hits, &texture_uploads, &texture_rewrites);
    CHECK(texture_hits == 1 && texture_uploads == 4 && texture_rewrites == 2,
          "P8 palette rewrite replaces one cached upload");

    for (i = 0; i < 4; ++i)
        mip_pixels[i] = 0xFFFF0000;
    mip_pixels[4] = 0xFF00FF00;
    memset(&mip_texture, 0, sizeof mip_texture);
    mip_texture.offset = mip_va;
    mip_texture.width = mip_texture.height = 2;
    mip_texture.color = 0x06;
    mip_texture.addr_u = mip_texture.addr_v = 3;
    mip_texture.levels = 2;
    mip_texture.filter = (3u << 16) | (1u << 24);
    nv2a_pb_exec_method(0, 0x1B0C,
                        (0x100u << 18) | (0x100u << 6));
    batch.texture = &mip_texture;
    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF000000, 0);
    bruteforce_vulkan_test_draw(&surface, &batch);
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back forced lower mip");
    CHECK(pixels[0] == 0xFF00FF00,
          "programmed LOD clamps select the supplied lower mip");
    mip_pixels[4] = 0xFF0000FF;
    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF000000, 0);
    bruteforce_vulkan_test_draw(&surface, &batch);
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back rewritten lower mip");
    CHECK(pixels[0] == 0xFF0000FF,
          "lower-mip rewrites invalidate the exact texture snapshot");
    nv2a_pb_exec_method(0, 0x1B0C, 0);

    memset(xquad, 0, sizeof xquad);
    xquad[0].x = 0.0f; xquad[0].y = 0.0f;
    xquad[1].x = 4.0f; xquad[1].y = 0.0f;
    xquad[2].x = 0.0f; xquad[2].y = 4.0f;
    xquad[3].x = 4.0f; xquad[3].y = 0.0f;
    xquad[4].x = 4.0f; xquad[4].y = 4.0f;
    xquad[5].x = 0.0f; xquad[5].y = 4.0f;
    for (i = 0; i < 6; ++i) {
        unsigned stage;
        xquad[i].rhw = 1.0f;
        xquad[i].d0[0] = xquad[i].d0[1] =
            xquad[i].d0[2] = xquad[i].d0[3] = 1.0f;
        for (stage = 0; stage < 4; ++stage)
            xquad[i].tc[stage][3] = 1.0f;
    }
    memset(&xbatch, 0, sizeof xbatch);
    xbatch.vertices = xquad;
    xbatch.count = 6;
    xbatch.state = &state;
    xbatch.tex_valid[0] = xbatch.tex_valid[1] = 1;
    xbatch.tex_normalized[0] = xbatch.tex_normalized[1] = 1;
    xbatch.tex[0] = texture;
    xbatch.tex[0].color = 0x12;
    xbatch.tex[0].pitch = 4;
    xbatch.tex[0].palette = 0;
    xbatch.tex[0].palette_entries = 0;
    xbatch.tex[1] = xbatch.tex[0];
    xbatch.tex[1].offset = texture1_va;
    *texture_pixel = 0xFFFF00FF;
    *texture1_pixel = 0xFFFFFF00;
    memset(&combiner, 0, sizeof combiner);
    combiner.control = 1;
    combiner.stage_program = 1u | (1u << 5);
    combiner.color_icw[0] = 0x08u << 24 | 0x09u << 16;
    combiner.alpha_icw[0] = 0x18u << 24 | 0x19u << 16;
    combiner.color_ocw[0] = 0x0Cu << 4;
    combiner.alpha_ocw[0] = 0x0Cu << 4;
    xbatch.rc = &combiner;
    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF000000, 0);
    bruteforce_vulkan_test_xdraw(&surface, &xbatch);
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back extended two-stage combiner");
    CHECK(pixels[0] == 0xFFFF0000,
          "extended combiner multiplies texture stages zero and one");

    memset(&surface.window_clip, 0, sizeof surface.window_clip);
    nv2a_window_clip_write(&surface.window_clip, 0, 0, 0);
    nv2a_window_clip_write(&surface.window_clip, 1, 0, 0);
    surface.window_clip_enabled = 1;
    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF000000, 0);
    bruteforce_vulkan_test_xdraw(&surface, &xbatch);
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back window-clipped extended draw");
    CHECK(pixels[0] == 0xFFFF0000 && pixels[1] == 0xFF000000,
          "CPU-transformed extended draws honor the Vulkan window clip");
    surface.window_clip_enabled = 0;
    memset(&surface.window_clip, 0, sizeof surface.window_clip);

    memset(cube_bytes, 0, 6 * 128);
    for (i = 0; i < 6; ++i)
        *(uint32_t *)(cube_bytes + i * 128) = 0xFF000000u | (i + 1);
    *(uint32_t *)cube_bytes = 0xFF0000FF;
    memset(&combiner, 0, sizeof combiner);
    combiner.control = 1;
    combiner.stage_program = 3;
    combiner.color_icw[0] = 0x08u << 24 | 0x04u << 16;
    combiner.alpha_icw[0] = 0x18u << 24 | 0x14u << 16;
    combiner.color_ocw[0] = 0x0Cu << 4;
    combiner.alpha_ocw[0] = 0x0Cu << 4;
    xbatch.rc = &combiner;
    xbatch.tex_valid[1] = 0;
    xbatch.tex_cube[0] = 1;
    xbatch.tex[0].offset = cube_va;
    for (i = 0; i < 6; ++i)
        xquad[i].tc[0][0] = 1.0f;
    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF000000, 0);
    bruteforce_vulkan_test_xdraw(&surface, &xbatch);
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back extended cube-map sample");
    CHECK(pixels[0] == 0xFF0000FF,
          "extended cube-map stage selects the positive-X face");

    memset(cube_bytes, 0, 6 * 128);
    for (i = 0; i < 6; ++i) {
        uint32_t *face = (uint32_t *)(cube_bytes + i * 128);
        unsigned j;
        for (j = 0; j < 4; ++j)
            face[j] = 0xFFFF0000;
        face[4] = i == 0 ? 0xFF00FF00 : 0xFF000000u | (i + 1);
    }
    cube_mip_texture = xbatch.tex[0];
    cube_mip_texture.width = cube_mip_texture.height = 2;
    cube_mip_texture.pitch = 0;
    cube_mip_texture.color = 0x06;
    cube_mip_texture.levels = 2;
    cube_mip_texture.filter = (3u << 16) | (1u << 24);
    xbatch.tex[0] = cube_mip_texture;
    nv2a_pb_exec_method(0, 0x1B0C,
                        (0x100u << 18) | (0x100u << 6));
    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF000000, 0);
    bruteforce_vulkan_test_xdraw(&surface, &xbatch);
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back forced lower cube mip");
    CHECK(pixels[0] == 0xFF00FF00,
          "cube face stride and programmed LOD select the positive-X lower mip");
    nv2a_pb_exec_method(0, 0x1B0C, 0);

    xbatch.rc = NULL;
    xbatch.tex_cube[0] = 0;
    xbatch.tex[0] = texture;
    xbatch.tex[0].color = 0x12;
    xbatch.tex[0].pitch = 4;
    xbatch.tex[0].palette = 0;
    xbatch.tex[0].palette_entries = 0;
    xbatch.tex[0].color = 0x2E;
    xbatch.tex[0].offset = cube_va;
    for (i = 0; i < 6; ++i)
        xquad[i].tc[0][0] = 0.0f;
    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF000000, 0);
    bruteforce_vulkan_test_xdraw(&surface, &xbatch);
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back unsupported packed-depth texture fallback");
    CHECK(pixels[0] == 0xFFFFFFFF,
          "non-aliased packed-depth texture samples white like the CPU path");

    *texture_pixel = 0xFF00FFFF;
    xbatch.tex[0].color = 0x12;
    xbatch.tex[0].offset = texture_va;
    for (i = 0; i < 6; ++i) {
        xquad[i].d0[0] = 1.0f;
        xquad[i].d0[1] = 1.0f;
        xquad[i].d0[2] = 0.0f;
        xquad[i].d0[3] = 1.0f;
        xquad[i].tc[0][0] = 0.0f;
    }
    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF000000, 0);
    bruteforce_vulkan_test_zpass(NV2A_ZPASS_CLEAR);
    bruteforce_vulkan_test_zpass(NV2A_ZPASS_BEGIN);
    bruteforce_vulkan_test_xdraw(&surface, &xbatch);
    bruteforce_vulkan_test_zpass(NV2A_ZPASS_END);
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back extended default combiner");
    CHECK(pixels[0] == 0xFF00FF00,
          "extended null combiner falls back to texture zero times diffuse");
    CHECK(bruteforce_vulkan_test_zpass_count() == 16,
          "visibility query counts extended-draw surface samples");
    bruteforce_vulkan_test_zpass(NV2A_ZPASS_CLEAR);

    batch.texture = NULL;
    state.zeta_va = depth_va;
    state.depth_test_enable = 1;
    state.depth_write = 1;
    state.depth_func = 0x201;
    bruteforce_vulkan_test_clear(&surface, &state, 0xF1, 0xFF000000, 0xFFFFFF00);
    bruteforce_vulkan_test_clear(&surface, &state, 0x40, 0xFF0000CC, 0);
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back partial color clear with depth attached");
    CHECK(pixels[0] == 0xFF0000CC,
          "partial color clear uses a depth-compatible pipeline");
    bruteforce_vulkan_test_clear(&surface, &state, 0xF1, 0xFF000000, 0xFFFFFF00);
    memset(&surface.window_clip, 0, sizeof surface.window_clip);
    nv2a_window_clip_write(&surface.window_clip, 0, 0, 0);
    nv2a_window_clip_write(&surface.window_clip, 1, 0, 0);
    surface.window_clip_enabled = 1;
    for (i = 0; i < 3; ++i) {
        vertices[i].z = 16777215.0f * 0.25f;
        vertices[i].diffuse = 0xFFFF0000;
    }
    bruteforce_vulkan_test_draw(&surface, &batch);
    surface.window_clip_enabled = 0;
    memset(&surface.window_clip, 0, sizeof surface.window_clip);
    for (i = 0; i < 3; ++i) {
        vertices[i].z = 16777215.0f * 0.75f;
        vertices[i].diffuse = 0xFF00FF00;
    }
    bruteforce_vulkan_test_draw(&surface, &batch);
    CHECK(bruteforce_vulkan_test_readback(color_va), "read back depth-tested triangle");
    CHECK(pixels[0] == 0xFFFF0000, "near triangle rejects the later far triangle");
    CHECK(pixels[1] == 0xFF00FF00,
          "window-clipped fragment does not write depth");

    state = default_state();
    memset(quad, 0, sizeof quad);
    quad[0].x = 0.0f; quad[0].y = 0.0f;
    quad[1].x = 4.0f; quad[1].y = 0.0f;
    quad[2].x = 0.0f; quad[2].y = 4.0f;
    quad[3].x = 4.0f; quad[3].y = 0.0f;
    quad[4].x = 4.0f; quad[4].y = 4.0f;
    quad[5].x = 0.0f; quad[5].y = 4.0f;
    for (i = 0; i < 6; ++i) {
        quad[i].rhw = 1.0f;
        quad[i].diffuse = 0xFFFFFFFF;
    }
    batch.vertices = quad;
    batch.count = 6;
    batch.state = &state;
    batch.texture = NULL;
    bruteforce_vulkan_test_zpass(NV2A_ZPASS_CLEAR);
    bruteforce_vulkan_test_zpass(NV2A_ZPASS_BEGIN);
    bruteforce_vulkan_test_draw(&surface, &batch);
    bruteforce_vulkan_test_zpass(NV2A_ZPASS_END);
    CHECK(bruteforce_vulkan_test_zpass_count() == 16,
          "visibility query counts passed surface samples");
    bruteforce_vulkan_test_zpass(NV2A_ZPASS_CLEAR);
    CHECK(bruteforce_vulkan_test_zpass_count() == 0,
          "visibility clear discards prior samples");
    bruteforce_vulkan_test_zpass(NV2A_ZPASS_BEGIN);
    bruteforce_vulkan_test_draw(&surface, &batch);
    bruteforce_vulkan_test_draw(&surface, &batch);
    bruteforce_vulkan_test_draw(&surface, &batch);
    bruteforce_vulkan_test_zpass(NV2A_ZPASS_END);
    CHECK(bruteforce_vulkan_test_zpass_count() == 48,
          "batched visibility queries retain each draw result");
    bruteforce_vulkan_test_zpass(NV2A_ZPASS_CLEAR);
    surface.aa_sx = surface.aa_sy = 2;
    bruteforce_vulkan_test_zpass(NV2A_ZPASS_BEGIN);
    bruteforce_vulkan_test_draw(&surface, &batch);
    bruteforce_vulkan_test_zpass(NV2A_ZPASS_END);
    CHECK(bruteforce_vulkan_test_zpass_count() == 4,
          "visibility count is normalized to logical guest pixels");
    bruteforce_vulkan_test_zpass(NV2A_ZPASS_CLEAR);
    surface.aa_sx = surface.aa_sy = 1;

    memset(&surface16, 0, sizeof surface16);
    surface16.color_va = color16_va;
    surface16.width = 4;
    surface16.height = 4;
    surface16.pitch = 8;
    surface16.bytes_per_pixel = 2;
    surface16.aa_sx = surface16.aa_sy = 1;
    memset(pixels16, 0, 32);
    state = default_state();
    bruteforce_vulkan_test_clear(&surface16, &state, 0xF0, 0xFFFF0000, 0);
    CHECK(bruteforce_vulkan_test_readback(color16_va), "read back RGB565 clear");
    for (i = 0; i < 16; ++i)
        CHECK(pixels16[i] == 0xF800, "BGRA8 render target converts to RGB565");

    state = default_state();
    batch.vertices = quad;
    batch.count = 6;
    batch.state = &state;
    batch.texture = NULL;
    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF000000, 0);
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "establish batching stress-test surface");
    bruteforce_vulkan_test_submission_stats(
        &draws_before, &submissions_before, NULL);
    for (i = 0; i < 300; ++i)
        bruteforce_vulkan_test_draw(&surface, &batch);
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back batched draw stress test");
    for (i = 0; i < 16; ++i)
        CHECK(pixels[i] == 0xFFFFFFFF,
              "batched draw rollover preserves rendered output");
    bruteforce_vulkan_test_submission_stats(
        &draws_after, &submissions_after, &max_batch_operations);
    CHECK(draws_after - draws_before == 300,
          "batching stress test submitted every draw");
    CHECK(submissions_after - submissions_before == 3,
          "300 draws use two full batches and one readback batch");
    CHECK(max_batch_operations == 128,
          "bounded command batch reaches but does not exceed 128 operations");
    return 1;
}

typedef struct TestVisibilityReport {
    uint64_t stamp;
    uint32_t count;
    uint32_t status;
} TestVisibilityReport;

static int run_async_visibility_test(void)
{
    enum { REPORT_COUNT = 300, REPORT_RESET = 150 };
    const uint32_t color_va = XBOX_CONTIG_BASE + 0x20000;
    const uint32_t report_va = XBOX_CONTIG_BASE + 0x29000;
    Nv2aSurface surface;
    Nv2aRenderState state = default_state();
    Nv2aVertex quad[6];
    Nv2aBatch batch;
    TestVisibilityReport *reports =
        (TestVisibilityReport *)((uintptr_t)report_va + xbox_GetMemoryOffset());
    uint32_t *pixels =
        (uint32_t *)((uintptr_t)color_va + xbox_GetMemoryOffset());
    uint64_t submissions_before;
    uint64_t submissions_after;
    uint64_t deferred_before;
    uint64_t deferred_after;
    unsigned i;

    memset(&surface, 0, sizeof surface);
    surface.color_va = color_va;
    surface.width = 4;
    surface.height = 4;
    surface.pitch = 16;
    surface.bytes_per_pixel = 4;
    surface.aa_sx = surface.aa_sy = 1;
    memset(quad, 0, sizeof quad);
    quad[0].x = 0.0f; quad[0].y = 0.0f;
    quad[1].x = 4.0f; quad[1].y = 0.0f;
    quad[2].x = 0.0f; quad[2].y = 4.0f;
    quad[3].x = 4.0f; quad[3].y = 0.0f;
    quad[4].x = 4.0f; quad[4].y = 4.0f;
    quad[5].x = 0.0f; quad[5].y = 4.0f;
    for (i = 0; i < 6; ++i) {
        quad[i].rhw = 1.0f;
        quad[i].diffuse = 0xFFFFFFFF;
    }
    memset(&batch, 0, sizeof batch);
    batch.vertices = quad;
    batch.count = 6;
    batch.state = &state;
    memset(reports, 0, (REPORT_COUNT + 1) * sizeof *reports);
    for (i = 0; i <= REPORT_COUNT; ++i)
        reports[i].status = UINT32_MAX;

    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF000000, 0);
    bruteforce_vulkan_test_zpass(NV2A_ZPASS_CLEAR);
    bruteforce_vulkan_test_zpass(NV2A_ZPASS_BEGIN);
    bruteforce_vulkan_test_draw(&surface, &batch);
    bruteforce_vulkan_test_zpass(NV2A_ZPASS_END);
    CHECK(bruteforce_vulkan_test_zpass_report(
              report_va + REPORT_COUNT * sizeof *reports, 10),
          "queue deferred visibility report");
    bruteforce_vulkan_test_set_oldest_zpass_age(-1000.0);
    bruteforce_vulkan_test_submission_stats(
        NULL, &submissions_before, NULL);
    bruteforce_vulkan_test_zpass_poll_stats(&deferred_before);
    nv2a_pb_exec_poll();
    bruteforce_vulkan_test_submission_stats(
        NULL, &submissions_after, NULL);
    bruteforce_vulkan_test_zpass_poll_stats(&deferred_after);
    CHECK(submissions_after == submissions_before,
          "unactionable visibility poll does not flush");
    CHECK(deferred_after == deferred_before + 1,
          "unactionable visibility poll is deferred");
    CHECK(reports[REPORT_COUNT].status == UINT32_MAX,
          "deferred visibility report remains pending");
    bruteforce_vulkan_test_set_oldest_zpass_age(1.0);
    for (i = 0;
         i < 100000 && reports[REPORT_COUNT].status == UINT32_MAX;
         ++i) {
        nv2a_pb_exec_poll();
        SwitchToThread();
    }
    CHECK(reports[REPORT_COUNT].status == 0,
          "aged visibility report completes");
    CHECK(reports[REPORT_COUNT].stamp == 10,
          "aged visibility report preserves its stamp");
    CHECK(reports[REPORT_COUNT].count == 16,
          "aged visibility report preserves its exact count");

    bruteforce_vulkan_test_submission_stats(
        NULL, &submissions_before, NULL);
    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF000000, 0);
    bruteforce_vulkan_test_zpass(NV2A_ZPASS_CLEAR);
    for (i = 0; i < REPORT_COUNT; ++i) {
        if (i == REPORT_RESET)
            bruteforce_vulkan_test_zpass(NV2A_ZPASS_CLEAR);
        bruteforce_vulkan_test_zpass(NV2A_ZPASS_BEGIN);
        bruteforce_vulkan_test_draw(&surface, &batch);
        bruteforce_vulkan_test_zpass(NV2A_ZPASS_END);
        CHECK(bruteforce_vulkan_test_zpass_report(
                  report_va + i * sizeof *reports, i + 11),
              "queue asynchronous visibility report");
    }

    for (i = 0;
         i < 100000 && reports[REPORT_COUNT - 1].status == UINT32_MAX;
         ++i) {
        nv2a_pb_exec_poll();
        SwitchToThread();
    }
    for (i = 0; i < REPORT_COUNT; ++i) {
        uint32_t expected = (i < REPORT_RESET
                           ? i + 1 : i - REPORT_RESET + 1) * 16;
        CHECK(reports[i].status == 0,
              "asynchronous visibility report completes");
        CHECK(reports[i].stamp == i + 11,
              "asynchronous visibility report preserves its stamp");
        CHECK(reports[i].count == expected,
              "asynchronous visibility report has an ordered exact count");
    }
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back asynchronous visibility draws");
    bruteforce_vulkan_test_submission_stats(
        NULL, &submissions_after, NULL);
    CHECK(submissions_after - submissions_before == 4,
          "300 asynchronous reports share bounded draw and readback batches");
    for (i = 0; i < 16; ++i)
        CHECK(pixels[i] == 0xFFFFFFFF,
              "asynchronous visibility preserves rendered output");
    return 1;
}

static LRESULT CALLBACK vulkan_present_window_proc(
    HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
    return DefWindowProcA(window, message, wparam, lparam);
}

static int resize_client(HWND window, uint32_t width, uint32_t height)
{
    RECT rect = { 0, 0, (LONG)width, (LONG)height };
    DWORD style = (DWORD)GetWindowLongPtrA(window, GWL_STYLE);
    DWORD ex_style = (DWORD)GetWindowLongPtrA(window, GWL_EXSTYLE);
    if (!AdjustWindowRectEx(&rect, style, FALSE, ex_style))
        return 0;
    return SetWindowPos(
        window, NULL, 0, 0, rect.right - rect.left, rect.bottom - rect.top,
        SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static void pump_window_messages(void)
{
    MSG message;
    while (PeekMessageA(&message, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&message);
        DispatchMessageA(&message);
    }
}

static int check_presented_output(uint32_t expected)
{
    const uint32_t *pixels;
    uint32_t width;
    uint32_t height;
    CHECK(bruteforce_vulkan_present_test_output(
              &pixels, &width, &height),
          "read the composed Vulkan swap-chain output");
    CHECK(pixels[(size_t)(height / 2) * width + width / 2] == expected,
          "preserve the source color at the fitted output center");
    CHECK(pixels[0] == 0xFF000000 &&
          pixels[(size_t)(height - 1) * width + width - 1] == 0xFF000000,
          "clear the fitted output bars to opaque black");
    return 1;
}

static int run_presentation_test(void)
{
    static const char class_name[] = "BruteForceVulkanPresentFixture";
    const uint32_t color_va = XBOX_CONTIG_BASE + 0x68000;
    WNDCLASSA window_class;
    HWND window;
    Nv2aSurface surface;
    Nv2aRenderState state = default_state();
    uint32_t *pixels =
        (uint32_t *)((uintptr_t)color_va + xbox_GetMemoryOffset());
    uint32_t output_width_before;
    uint32_t output_height_before;
    uint32_t output_width_after;
    uint32_t output_height_after;
    uint32_t output_width_fullscreen;
    uint32_t output_height_fullscreen;
    uint64_t frame_id;
    uint64_t native_frames;
    uint64_t cpu_frames;
    uint64_t cpu_forced_frames;
    uint64_t cpu_missing_frames;
    uint64_t dropped_sources;
    uint64_t coalesced_sources;
    uint64_t forced_sources;
    uint64_t stale_sources;
    uint64_t last_frame_id;
    uint64_t swapchain_generations;
    RECT windowed_rect;
    MONITORINFO monitor;
    LONG_PTR windowed_style;
    unsigned i;

    memset(&window_class, 0, sizeof window_class);
    window_class.lpfnWndProc = vulkan_present_window_proc;
    window_class.hInstance = GetModuleHandleA(NULL);
    window_class.lpszClassName = class_name;
    CHECK(RegisterClassA(&window_class) != 0,
          "register Vulkan presentation fixture window");
    window = CreateWindowExA(
        0, class_name, "Vulkan presentation fixture", WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 320, 240,
        NULL, NULL, window_class.hInstance, NULL);
    CHECK(window != NULL, "create Vulkan presentation fixture window");
    CHECK(resize_client(window, 320, 240),
          "size Vulkan presentation fixture client");
    ShowWindow(window, SW_SHOWNOACTIVATE);
    UpdateWindow(window);
    pump_window_messages();

    CHECK(recomp_present_provider_initialize(window, 4, 4) == 1,
          "initialize Vulkan presentation provider");
    CHECK(recomp_present_provider_active(),
          "Vulkan presentation provider is active");

    memset(&surface, 0, sizeof surface);
    surface.color_va = color_va;
    surface.width = 4;
    surface.height = 4;
    surface.pitch = 16;
    surface.bytes_per_pixel = 4;
    surface.aa_sx = surface.aa_sy = 1;
    frame_id = xbox_FramebufferWindowNextFrameId();
    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF336699, 0);
    CHECK(bruteforce_vulkan_test_flip_readback(color_va),
          "publish a completed Vulkan presentation source");
    for (i = 0; i < 3; ++i)
        CHECK(bruteforce_vulkan_test_flip_readback(color_va),
              "coalesce a bounded ready Vulkan presentation source");
    for (i = 0; i < 16; ++i)
        CHECK(pixels[i] == 0xFF336699,
              "native source publication preserves mandatory readback");
    CHECK(recomp_present_provider_present(
              pixels, 4, 4, 1, frame_id) == 1,
          "present an exact-frame native Vulkan source");
    CHECK(check_presented_output(0xFF336699),
          "verify the composed native Vulkan output");
    bruteforce_vulkan_present_test_stats(
        &native_frames, &cpu_frames, &cpu_forced_frames, &cpu_missing_frames,
        &dropped_sources, &coalesced_sources, &forced_sources, &stale_sources,
        &last_frame_id,
        &swapchain_generations);
    CHECK(native_frames == 1 && cpu_frames == 0 &&
          cpu_forced_frames == 0 && cpu_missing_frames == 0 &&
          dropped_sources == 1 && coalesced_sources == 1 &&
          forced_sources == 0 && stale_sources == 0 &&
          last_frame_id == frame_id && swapchain_generations == 1,
          "record exact native routing and bounded ready-source coalescing");
    CHECK(recomp_present_provider_output_size(
              &output_width_before, &output_height_before) == 1,
          "query the fitted Vulkan presentation size");

    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF112233, 0);
    CHECK(bruteforce_vulkan_test_flip_readback(color_va),
          "queue a Vulkan source for forced CPU presentation");
    CHECK(resize_client(window, 480, 320),
          "resize Vulkan presentation fixture client");
    pump_window_messages();
    CHECK(recomp_present_provider_output_size(
              &output_width_after, &output_height_after) == 1 &&
          output_width_after > output_width_before &&
          output_height_after > output_height_before,
          "update fitted output size after window resize");
    CHECK(recomp_present_provider_present(
              pixels, 4, 4, 0, frame_id) == 1,
          "force CPU presentation while discarding a queued native source");
    CHECK(check_presented_output(0xFF112233),
          "verify the composed forced-CPU Vulkan output");
    bruteforce_vulkan_present_test_stats(
        &native_frames, &cpu_frames, &cpu_forced_frames, &cpu_missing_frames,
        &dropped_sources, &coalesced_sources, &forced_sources, &stale_sources,
        &last_frame_id,
        &swapchain_generations);
    CHECK(native_frames == 1 && cpu_frames == 1 &&
          cpu_forced_frames == 1 && cpu_missing_frames == 0 &&
          dropped_sources >= 2 && coalesced_sources == 1 &&
          forced_sources >= 1 && stale_sources == 0 &&
          last_frame_id == frame_id &&
          swapchain_generations >= 2,
          "record CPU fallback, source discard, and swap-chain recreation");

    for (i = 0; i < 16; ++i)
        pixels[i] = 0xFF445566;
    CHECK(bruteforce_vulkan_test_flip_readback(color_va),
          "preserve a clean CPU-written presentation frame");
    for (i = 0; i < 16; ++i)
        CHECK(pixels[i] == 0xFF445566,
              "CPU-owned presentation frame remains guest-visible");
    CHECK(recomp_present_provider_present(
              pixels, 4, 4, 1, frame_id) == 1,
          "use CPU fallback when no current native source is eligible");
    CHECK(check_presented_output(0xFF445566),
          "verify the composed source-allowed CPU output");
    bruteforce_vulkan_present_test_stats(
        &native_frames, &cpu_frames, &cpu_forced_frames, &cpu_missing_frames,
        &dropped_sources, &coalesced_sources, &forced_sources, &stale_sources,
        &last_frame_id,
        &swapchain_generations);
    CHECK(native_frames == 1 && cpu_frames == 2 &&
          cpu_forced_frames == 1 && cpu_missing_frames == 1 &&
          coalesced_sources == 1 && forced_sources >= 1 &&
          stale_sources == 0 &&
          last_frame_id == frame_id,
          "keep clean CPU-written frames off the stale native source route");

    monitor.cbSize = sizeof monitor;
    CHECK(GetWindowRect(window, &windowed_rect) &&
          GetMonitorInfoA(
              MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor),
          "read window and monitor bounds before fullscreen");
    windowed_style = GetWindowLongPtrA(window, GWL_STYLE);
    SetWindowLongPtrA(
        window, GWL_STYLE,
        (windowed_style & ~WS_OVERLAPPEDWINDOW) | WS_POPUP);
    CHECK(SetWindowPos(
              window, HWND_TOP, monitor.rcMonitor.left, monitor.rcMonitor.top,
              monitor.rcMonitor.right - monitor.rcMonitor.left,
              monitor.rcMonitor.bottom - monitor.rcMonitor.top,
              SWP_FRAMECHANGED | SWP_SHOWWINDOW | SWP_NOACTIVATE),
          "enter borderless fullscreen for Vulkan presentation");
    pump_window_messages();
    CHECK(recomp_present_provider_output_size(
              &output_width_fullscreen, &output_height_fullscreen) == 1 &&
          output_width_fullscreen > output_width_after &&
          output_height_fullscreen > output_height_after,
          "fit Vulkan output to the fullscreen client");
    CHECK(recomp_present_provider_present(
              pixels, 4, 4, 1, frame_id) == 1,
          "recreate and present after entering borderless fullscreen");
    CHECK(check_presented_output(0xFF445566),
          "verify the composed fullscreen Vulkan output");
    bruteforce_vulkan_present_test_stats(
        &native_frames, &cpu_frames, &cpu_forced_frames, &cpu_missing_frames,
        &dropped_sources, &coalesced_sources, &forced_sources, &stale_sources,
        &last_frame_id, &swapchain_generations);
    CHECK(native_frames == 1 && cpu_frames == 3 &&
          cpu_forced_frames == 1 && cpu_missing_frames == 2 &&
          swapchain_generations >= 3,
          "record CPU fallback and swap-chain recreation in fullscreen");
    SetWindowLongPtrA(window, GWL_STYLE, windowed_style);
    CHECK(SetWindowPos(
              window, NULL, windowed_rect.left, windowed_rect.top,
              windowed_rect.right - windowed_rect.left,
              windowed_rect.bottom - windowed_rect.top,
              SWP_FRAMECHANGED | SWP_NOZORDER | SWP_SHOWWINDOW |
              SWP_NOACTIVATE),
          "restore the Vulkan presentation fixture window");
    pump_window_messages();

    bruteforce_vulkan_present_test_fail("acquire-surface-lost");
    CHECK(recomp_present_provider_present(
              pixels, 4, 4, 1, frame_id) == -1,
          "surface loss stops native presentation explicitly");
    CHECK(bruteforce_vulkan_test_validation_errors() == 0,
          "Vulkan presentation reported no validation errors");

    recomp_present_provider_shutdown();
    CHECK(!recomp_present_provider_active(),
          "shut down Vulkan presentation before backend destruction");
    DestroyWindow(window);
    UnregisterClassA(class_name, window_class.hInstance);
    return 1;
}

#define SCALED_SIZE 8
#define SCALED_RED 0xFFFF0000u
#define SCALED_GREEN 0xFF00FF00u
#define SCALED_BLUE 0xFF0000FFu
#define SCALED_BLACK 0xFF000000u

static void make_quad(Nv2aVertex quad[6], float x0, float y0,
                      float x1, float y1, float z, uint32_t color)
{
    static const int corners[6][2] = {
        { 0, 0 }, { 1, 0 }, { 0, 1 }, { 1, 0 }, { 1, 1 }, { 0, 1 },
    };
    unsigned i;
    memset(quad, 0, 6 * sizeof *quad);
    for (i = 0; i < 6; ++i) {
        quad[i].x = corners[i][0] ? x1 : x0;
        quad[i].y = corners[i][1] ? y1 : y0;
        quad[i].z = z;
        quad[i].rhw = 1.0f;
        quad[i].diffuse = color;
        quad[i].u = quad[i].x;
        quad[i].v = quad[i].y;
    }
}

static int scaled_pixels_match(const uint32_t *pixels, uint32_t left,
                               uint32_t inside, uint32_t outside)
{
    unsigned x;
    unsigned y;
    for (y = 0; y < SCALED_SIZE; ++y)
        for (x = 0; x < SCALED_SIZE; ++x)
            if (pixels[y * SCALED_SIZE + x] != (x < left ? inside : outside))
                return 0;
    return 1;
}

static void set_clear_rect(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1)
{
    nv2a_pb_exec_method(0, 0x1D98, ((x1 - 1) << 16) | x0);
    nv2a_pb_exec_method(0, 0x1D9C, ((y1 - 1) << 16) | y0);
}

/*
 * Runs in a child process with RECOMP_GPU_SCALE=2: an 8x8 guest surface
 * renders into a 16x16 physical image. Edges chosen on even physical pixels
 * make every checked guest pixel exact after the box downsample.
 */
static int run_scaled_render_test(void)
{
    const uint32_t color_va = XBOX_CONTIG_BASE + 0x70000;
    const uint32_t target_va = XBOX_CONTIG_BASE + 0x71000;
    const uint32_t depth_va = XBOX_CONTIG_BASE + 0x72000;
    Nv2aSurface surface;
    Nv2aSurface target;
    Nv2aRenderState state = default_state();
    Nv2aVertex quad[6];
    Nv2aTexture texture;
    Nv2aBatch batch;
    uint32_t *pixels =
        (uint32_t *)((uintptr_t)color_va + xbox_GetMemoryOffset());
    uint32_t *target_pixels =
        (uint32_t *)((uintptr_t)target_va + xbox_GetMemoryOffset());
    uint32_t red;
    unsigned i;
    unsigned x;
    unsigned y;

    memset(&surface, 0, sizeof surface);
    surface.color_va = color_va;
    surface.width = SCALED_SIZE;
    surface.height = SCALED_SIZE;
    surface.pitch = SCALED_SIZE * 4;
    surface.bytes_per_pixel = 4;
    surface.aa_sx = surface.aa_sy = 1;
    target = surface;
    target.color_va = target_va;
    memset(pixels, 0, SCALED_SIZE * SCALED_SIZE * 4);
    memset(target_pixels, 0, SCALED_SIZE * SCALED_SIZE * 4);
    memset(&batch, 0, sizeof batch);
    batch.vertices = quad;
    batch.count = 6;
    batch.state = &state;
    set_clear_rect(0, 0, 0x1000, 0x1000);

    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, 0xFF336699, 0);
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back scaled full clear");
    for (i = 0; i < SCALED_SIZE * SCALED_SIZE; ++i)
        CHECK(pixels[i] == 0xFF336699, "scaled full clear is exact");

    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, SCALED_BLACK, 0);
    make_quad(quad, 0.0f, 0.0f, 4.0f, 8.0f, 0.0f, SCALED_RED);
    bruteforce_vulkan_test_draw(&surface, &batch);
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back scaled half-surface quad");
    CHECK(scaled_pixels_match(pixels, 4, SCALED_RED, SCALED_BLACK),
          "scaled draw resolves to the exact logical picture");

    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, SCALED_BLACK, 0);
    make_quad(quad, 0.0f, 0.0f, 0.5f, 8.0f, 0.0f, SCALED_RED);
    bruteforce_vulkan_test_draw(&surface, &batch);
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back a half-guest-pixel quad");
    red = (pixels[0] >> 16) & 0xFFu;
    CHECK(red >= 0x70u && red <= 0x90u && (pixels[0] & 0xFFFFu) == 0 &&
          pixels[1] == SCALED_BLACK,
          "half-guest-pixel coverage proves physical-resolution rendering");

    for (y = 0; y < SCALED_SIZE; ++y)
        for (x = 0; x < SCALED_SIZE; ++x)
            pixels[y * SCALED_SIZE + x] = x < 4 ? SCALED_BLUE : SCALED_GREEN;
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "detect a CPU-written scaled surface");
    make_quad(quad, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, SCALED_RED);
    bruteforce_vulkan_test_draw(&surface, &batch);
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back a draw over a seeded scaled surface");
    CHECK(pixels[0] == SCALED_RED, "draw over the seeded surface is kept");
    CHECK(pixels[1] == SCALED_BLUE && pixels[4 * SCALED_SIZE + 2] == SCALED_BLUE &&
          pixels[6 * SCALED_SIZE + 1] == SCALED_BLUE,
          "guest pixels seed the physical image away from color edges");
    CHECK(pixels[4 * SCALED_SIZE + 6] == SCALED_GREEN &&
          pixels[7 * SCALED_SIZE + 7] == SCALED_GREEN,
          "guest pixels seed the second color region");

    memset(&surface.window_clip, 0, sizeof surface.window_clip);
    nv2a_window_clip_write(&surface.window_clip, 0, 0, 0x00010000);
    nv2a_window_clip_write(&surface.window_clip, 1, 0, 0x00010000);
    surface.window_clip_enabled = 1;
    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, SCALED_BLACK, 0);
    make_quad(quad, 0.0f, 0.0f, 8.0f, 8.0f, 0.0f, SCALED_RED);
    bruteforce_vulkan_test_draw(&surface, &batch);
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back scaled window clip");
    surface.window_clip_enabled = 0;
    memset(&surface.window_clip, 0, sizeof surface.window_clip);
    for (y = 0; y < SCALED_SIZE; ++y)
        for (x = 0; x < SCALED_SIZE; ++x)
            CHECK(pixels[y * SCALED_SIZE + x] ==
                      (x < 2 && y < 2 ? SCALED_RED : SCALED_BLACK),
                  "window clip bounds scale to whole physical pixels");

    bruteforce_vulkan_test_zpass(NV2A_ZPASS_CLEAR);
    bruteforce_vulkan_test_zpass(NV2A_ZPASS_BEGIN);
    make_quad(quad, 0.0f, 0.0f, 8.0f, 8.0f, 0.0f, SCALED_RED);
    bruteforce_vulkan_test_draw(&surface, &batch);
    bruteforce_vulkan_test_zpass(NV2A_ZPASS_END);
    CHECK(bruteforce_vulkan_test_zpass_count() == 64,
          "scaled visibility counts guest pixels, not physical pixels");
    bruteforce_vulkan_test_zpass(NV2A_ZPASS_CLEAR);
    bruteforce_vulkan_test_zpass(NV2A_ZPASS_BEGIN);
    make_quad(quad, 0.0f, 0.0f, 4.0f, 8.0f, 0.0f, SCALED_RED);
    bruteforce_vulkan_test_draw(&surface, &batch);
    bruteforce_vulkan_test_zpass(NV2A_ZPASS_END);
    CHECK(bruteforce_vulkan_test_zpass_count() == 32,
          "scaled visibility normalizes partial coverage");
    bruteforce_vulkan_test_zpass(NV2A_ZPASS_CLEAR);

    state.zeta_va = depth_va;
    state.depth_test_enable = 1;
    state.depth_write = 1;
    state.depth_func = 0x201;
    bruteforce_vulkan_test_clear(&surface, &state, 0xF1, SCALED_BLACK,
                                 0xFFFFFF00);
    make_quad(quad, 0.0f, 0.0f, 8.0f, 8.0f, 16777215.0f * 0.25f, SCALED_RED);
    bruteforce_vulkan_test_draw(&surface, &batch);
    make_quad(quad, 0.0f, 0.0f, 8.0f, 8.0f, 16777215.0f * 0.75f, SCALED_GREEN);
    bruteforce_vulkan_test_draw(&surface, &batch);
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back scaled depth test");
    for (i = 0; i < SCALED_SIZE * SCALED_SIZE; ++i)
        CHECK(pixels[i] == SCALED_RED,
              "physical depth buffer rejects the far quad");
    state = default_state();

    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, SCALED_BLACK, 0);
    make_quad(quad, 0.0f, 0.0f, 4.0f, 8.0f, 0.0f, SCALED_RED);
    bruteforce_vulkan_test_draw(&surface, &batch);
    memset(&texture, 0, sizeof texture);
    texture.offset = color_va;
    texture.width = texture.height = SCALED_SIZE;
    texture.pitch = SCALED_SIZE * 4;
    texture.color = 0x12;
    texture.addr_u = texture.addr_v = 3;
    texture.levels = 1;
    texture.filter = (1u << 16) | (1u << 24);
    CHECK(bruteforce_vulkan_test_texture_aliases_surface(&texture),
          "scaled render-target texture alias is detected");
    batch.texture = &texture;
    bruteforce_vulkan_test_clear(&target, &state, 0xF0, SCALED_BLACK, 0);
    make_quad(quad, 0.0f, 0.0f, 8.0f, 8.0f, 0.0f, 0xFFFFFFFFu);
    bruteforce_vulkan_test_draw(&target, &batch);
    CHECK(bruteforce_vulkan_test_readback(target_va),
          "read back scaled full-surface alias");
    CHECK(scaled_pixels_match(target_pixels, 4, SCALED_RED, SCALED_BLACK),
          "full-surface alias samples the physical image in guest texels");

    texture.offset = color_va + 2 * 4;
    texture.width = texture.height = 4;
    bruteforce_vulkan_test_clear(&target, &state, 0xF0, SCALED_BLACK, 0);
    make_quad(quad, 0.0f, 0.0f, 4.0f, 4.0f, 0.0f, 0xFFFFFFFFu);
    bruteforce_vulkan_test_draw(&target, &batch);
    CHECK(bruteforce_vulkan_test_readback(target_va),
          "read back scaled subregion alias");
    for (y = 0; y < 4; ++y)
        for (x = 0; x < 4; ++x)
            CHECK(target_pixels[y * SCALED_SIZE + x] ==
                      (x < 2 ? SCALED_RED : SCALED_BLACK),
                  "subregion alias copies the matching physical region");
    CHECK(target_pixels[5 * SCALED_SIZE + 5] == SCALED_BLACK,
          "subregion alias leaves the uncovered target unchanged");
    batch.texture = NULL;

    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, SCALED_BLACK, 0);
    set_clear_rect(2, 2, 6, 6);
    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, SCALED_GREEN, 0);
    set_clear_rect(0, 0, 0x1000, 0x1000);
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back scaled clear rectangle");
    for (y = 0; y < SCALED_SIZE; ++y)
        for (x = 0; x < SCALED_SIZE; ++x)
            CHECK(pixels[y * SCALED_SIZE + x] ==
                      (x >= 2 && x < 6 && y >= 2 && y < 6
                           ? SCALED_GREEN : SCALED_BLACK),
                  "clear rectangle scales to whole physical pixels");
    return 1;
}

static int run_scaled_tests(const char *xbe_path)
{
    BruteforceRendererStartupResult result;
    if (!initialize_memory(xbe_path))
        return 0;
    CHECK(_putenv_s("RECOMP_VULKAN_PRESENT", "1") == 0 &&
          _putenv_s("RECOMP_PRESENT_VSYNC", "1") == 0 &&
          _putenv_s("RECOMP_PRESENT_FILTER", "point") == 0,
          "enable native presentation for the scaled fixture");
    result = bruteforce_vulkan_install(NULL);
    if (result.status == BRUTEFORCE_RENDERER_STARTUP_UNAVAILABLE) {
        fprintf(stderr, "SKIP: Vulkan unavailable at %s: %s\n",
                result.stage, result.reason);
        xbox_MemoryLayoutShutdown();
        return 77;
    }
    CHECK(result.status == BRUTEFORCE_RENDERER_STARTUP_SUCCESS, result.reason);
    CHECK(run_scaled_render_test(), "run scaled Vulkan rendering fixture");
    CHECK(run_presentation_test(),
          "run Vulkan presentation fixture with physical sources");
    CHECK(bruteforce_vulkan_test_validation_errors() == 0,
          "scaled Vulkan rendering reported no validation errors");
    bruteforce_vulkan_shutdown();
    xbox_MemoryLayoutShutdown();
    puts("Vulkan scaled clear/draw/readback/presentation: ok");
    return 1;
}

static int run_child(const char *xbe_path, const char *scale,
                     const char *flag, const char *name)
{
    char executable[MAX_PATH];
    char quoted_executable[MAX_PATH + 2];
    char quoted_xbe[MAX_PATH + 2];
    intptr_t code;
    DWORD length = GetModuleFileNameA(NULL, executable, sizeof executable);
    CHECK(length > 0 && length < sizeof executable,
          "locate the Vulkan fixture executable");
    CHECK(strlen(xbe_path) < MAX_PATH, "synthetic XBE path fits");
    snprintf(quoted_executable, sizeof quoted_executable, "\"%s\"", executable);
    snprintf(quoted_xbe, sizeof quoted_xbe, "\"%s\"", xbe_path);
    CHECK(_putenv_s("RECOMP_GPU_SCALE", scale) == 0, "select the child render scale");
    code = _spawnl(_P_WAIT, executable, quoted_executable, quoted_xbe,
                   flag, NULL);
    CHECK(_putenv_s("RECOMP_GPU_SCALE", "") == 0, "clear render scale");
    if (code == 77) {
        fprintf(stderr, "SKIP: %s Vulkan fixture found no device\n", name);
        return 1;
    }
    if (code != 0)
        fprintf(stderr, "FAIL: %s Vulkan fixture exited with %d\n", name, (int)code);
    CHECK(code == 0, "Vulkan child fixture passes in its own process");
    return 1;
}

static int red_dominant(uint32_t pixel)
{
    return ((pixel >> 16) & 0xFFu) >= 0x80u && ((pixel >> 8) & 0xFFu) < 0x80u;
}

static int half_red_picture(const uint32_t *pixels)
{
    unsigned x;
    unsigned y;
    for (y = 0; y < SCALED_SIZE; ++y)
        for (x = 0; x < SCALED_SIZE; ++x) {
            uint32_t pixel = pixels[y * SCALED_SIZE + x];
            if (x < 3 && pixel != SCALED_RED)
                return 0;
            if (x > 4 && pixel != SCALED_BLACK)
                return 0;
            if ((x == 3) != red_dominant(pixel) && x >= 3 && x <= 4)
                return 0;
        }
    return 1;
}

/*
 * Runs in a child process with RECOMP_GPU_SCALE=native. Output changes are
 * driven directly and through the presentation provider. A scale epoch must
 * resample GPU-authoritative color without reseeding from guest memory, clear
 * resized depth, and leave everything unchanged when allocation fails.
 */
static int run_native_render_test(void)
{
    const uint32_t color_va = XBOX_CONTIG_BASE + 0x74000;
    const uint32_t depth_va = XBOX_CONTIG_BASE + 0x75000;
    Nv2aSurface surface;
    Nv2aRenderState state = default_state();
    Nv2aVertex quad[6];
    Nv2aBatch batch;
    uint32_t *pixels =
        (uint32_t *)((uintptr_t)color_va + xbox_GetMemoryOffset());
    uint32_t width;
    uint32_t height;
    unsigned epoch;
    unsigned i;

    CHECK(gpu_scale_native() && fabsf(gpu_scale_value() - 2.0f) < 0.001f &&
          gpu_scale_epoch() == 0,
          "native mode starts at scale 2 in epoch 0");
    memset(&surface, 0, sizeof surface);
    surface.color_va = color_va;
    surface.width = SCALED_SIZE;
    surface.height = SCALED_SIZE;
    surface.pitch = SCALED_SIZE * 4;
    surface.bytes_per_pixel = 4;
    surface.aa_sx = surface.aa_sy = 1;
    memset(pixels, 0, SCALED_SIZE * SCALED_SIZE * 4);
    memset(&batch, 0, sizeof batch);
    batch.vertices = quad;
    batch.count = 6;
    batch.state = &state;
    set_clear_rect(0, 0, 0x1000, 0x1000);

    state.zeta_va = depth_va;
    state.depth_test_enable = 1;
    state.depth_write = 1;
    state.depth_func = 0x201;
    bruteforce_vulkan_test_clear(&surface, &state, 0xF1, SCALED_BLACK,
                                 0xFFFFFF00);
    make_quad(quad, 0.0f, 0.0f, 4.0f, 8.0f, 16777215.0f * 0.25f, SCALED_RED);
    bruteforce_vulkan_test_draw(&surface, &batch);
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back the initial native-scale picture");
    CHECK(scaled_pixels_match(pixels, 4, SCALED_RED, SCALED_BLACK),
          "initial native scale renders the exact logical picture");
    CHECK(bruteforce_vulkan_test_surface_size(color_va, &width, &height) &&
          width == 16 && height == 16, "initial color surface is 2x physical");
    CHECK(bruteforce_vulkan_test_depth_size(depth_va, &width, &height) &&
          width == 16 && height == 16, "initial depth surface is 2x physical");

    /* Same scale, different width: committed without a new epoch. */
    CHECK(bruteforce_vulkan_test_native_output(1280, 960),
          "commit a same-scale native output");
    CHECK(gpu_scale_epoch() == 0 && fabsf(gpu_scale_value() - 2.0f) < 0.001f,
          "same-scale output keeps the epoch");

    /*
     * Make guest memory stale: migration must resample the GPU picture, not
     * reseed it from guest bytes. Guest memory holds black; only the GPU
     * image holds the red half.
     */
    bruteforce_vulkan_test_clear(&surface, &state, 0xF1, SCALED_BLACK,
                                 0xFFFFFF00);
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back a black picture before the GPU-only draw");
    for (i = 0; i < SCALED_SIZE * SCALED_SIZE; ++i)
        CHECK(pixels[i] == SCALED_BLACK, "guest memory holds black");
    make_quad(quad, 0.0f, 0.0f, 4.0f, 8.0f, 16777215.0f * 0.25f, SCALED_RED);
    bruteforce_vulkan_test_draw(&surface, &batch);

    CHECK(_putenv_s("BRUTEFORCE_VULKAN_TEST_FAIL", "native-color") == 0,
          "inject a native color allocation failure");
    CHECK(!bruteforce_vulkan_test_native_output(1920, 1440),
          "failed color allocation rejects the output change");
    CHECK(_putenv_s("BRUTEFORCE_VULKAN_TEST_FAIL", "native-depth") == 0,
          "inject a native depth allocation failure");
    CHECK(!bruteforce_vulkan_test_native_output(1920, 1440),
          "failed depth allocation rejects the output change");
    CHECK(_putenv_s("BRUTEFORCE_VULKAN_TEST_FAIL", "") == 0,
          "clear native failure injection");
    CHECK(gpu_scale_epoch() == 0 && fabsf(gpu_scale_value() - 2.0f) < 0.001f,
          "failed output changes keep the scale and epoch");
    CHECK(bruteforce_vulkan_test_surface_size(color_va, &width, &height) &&
          width == 16 && height == 16,
          "failed output changes keep the color surface");
    CHECK(!bruteforce_vulkan_test_native_output(100, 100),
          "reject an output below the supported native scale");
    CHECK(gpu_scale_epoch() == 0, "rejected output keeps the epoch");

    CHECK(bruteforce_vulkan_test_native_output(1920, 1440),
          "migrate to native scale 3");
    CHECK(gpu_scale_epoch() == 1 && fabsf(gpu_scale_value() - 3.0f) < 0.001f,
          "scale 3 starts epoch 1");
    CHECK(bruteforce_vulkan_test_surface_size(color_va, &width, &height) &&
          width == 24 && height == 24, "color surface migrated to 3x");
    CHECK(bruteforce_vulkan_test_depth_size(depth_va, &width, &height) &&
          width == 24 && height == 24, "depth surface recreated at 3x");
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back the migrated color surface");
    CHECK(half_red_picture(pixels),
          "migration resamples the GPU picture instead of guest memory");

    /* Resized depth is cleared to the far plane; drawing resumes at 3x. */
    make_quad(quad, 0.0f, 0.0f, 8.0f, 8.0f, 16777215.0f * 0.75f, SCALED_GREEN);
    bruteforce_vulkan_test_draw(&surface, &batch);
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back a depth-tested draw after migration");
    for (i = 0; i < SCALED_SIZE * SCALED_SIZE; ++i)
        CHECK(pixels[i] == SCALED_GREEN,
              "recreated depth passes a draw nearer than the far plane");
    make_quad(quad, 0.0f, 0.0f, 4.0f, 8.0f, 16777215.0f * 0.9f, SCALED_RED);
    bruteforce_vulkan_test_draw(&surface, &batch);
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back a rejected draw after migration");
    for (i = 0; i < SCALED_SIZE * SCALED_SIZE; ++i)
        CHECK(pixels[i] == SCALED_GREEN,
              "recreated depth keeps writing and rejecting at 3x");

    state = default_state();
    bruteforce_vulkan_test_clear(&surface, &state, 0xF0, SCALED_BLACK, 0);
    make_quad(quad, 0.0f, 0.0f, 4.0f, 8.0f, 0.0f, SCALED_RED);
    bruteforce_vulkan_test_draw(&surface, &batch);
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back a 3x half-surface quad");
    CHECK(scaled_pixels_match(pixels, 4, SCALED_RED, SCALED_BLACK),
          "3x draw resolves to the exact logical picture");

    CHECK(bruteforce_vulkan_test_native_output(640, 480),
          "migrate to native scale 1");
    CHECK(gpu_scale_epoch() == 2 && fabsf(gpu_scale_value() - 1.0f) < 0.001f,
          "scale 1 starts epoch 2");
    CHECK(bruteforce_vulkan_test_surface_size(color_va, &width, &height) &&
          width == 8 && height == 8, "color surface migrated to logical size");
    CHECK(bruteforce_vulkan_test_readback(color_va),
          "read back the unscaled migrated surface");
    CHECK(half_red_picture(pixels),
          "box-downsampled migration keeps the picture");

    /* The live path: the provider's fitted 4:3 picture drives the epoch. */
    epoch = gpu_scale_epoch();
    CHECK(run_presentation_test(),
          "run Vulkan presentation fixture with native output");
    CHECK(gpu_scale_epoch() > epoch,
          "provider output changes advance the native scale epoch");
    return 1;
}

static int run_native_tests(const char *xbe_path)
{
    BruteforceRendererStartupResult result;
    if (!initialize_memory(xbe_path))
        return 0;
    CHECK(_putenv_s("RECOMP_VULKAN_PRESENT", "1") == 0 &&
          _putenv_s("RECOMP_PRESENT_VSYNC", "1") == 0 &&
          _putenv_s("RECOMP_PRESENT_FILTER", "point") == 0,
          "enable native presentation for the native-scale fixture");
    result = bruteforce_vulkan_install(NULL);
    if (result.status == BRUTEFORCE_RENDERER_STARTUP_UNAVAILABLE) {
        fprintf(stderr, "SKIP: Vulkan unavailable at %s: %s\n",
                result.stage, result.reason);
        xbox_MemoryLayoutShutdown();
        return 77;
    }
    CHECK(result.status == BRUTEFORCE_RENDERER_STARTUP_SUCCESS, result.reason);
    CHECK(run_native_render_test(), "run native-scale Vulkan fixture");
    CHECK(bruteforce_vulkan_test_validation_errors() == 0,
          "native-scale Vulkan rendering reported no validation errors");
    bruteforce_vulkan_shutdown();
    xbox_MemoryLayoutShutdown();
    puts("Vulkan native-scale migration/presentation: ok");
    return 1;
}

static int run_tests(const char *xbe_path)
{
    BruteforceRendererStartupResult result;
    if (!initialize_memory(xbe_path))
        return 0;
    CHECK(_putenv_s("RECOMP_PRESENT_VSYNC", "invalid") == 0,
          "set invalid Vulkan presentation pacing option");
    CHECK(!bruteforce_vulkan_present_test_parse_options(),
          "reject invalid Vulkan presentation pacing option");
    CHECK(_putenv_s("RECOMP_PRESENT_VSYNC", "") == 0,
          "clear invalid Vulkan presentation pacing option");
    CHECK(_putenv_s("RECOMP_PRESENT_FILTER", "invalid") == 0,
          "set invalid Vulkan presentation filter option");
    CHECK(!bruteforce_vulkan_present_test_parse_options(),
          "reject invalid Vulkan presentation filter option");
    CHECK(_putenv_s("RECOMP_PRESENT_FILTER", "fsr1") == 0,
          "set the D3D11 presenter's FSR 1 filter option");
    CHECK(bruteforce_vulkan_present_test_parse_options(),
          "accept the D3D11 presenter's FSR 1 filter option and keep linear");
    CHECK(_putenv_s("RECOMP_PRESENT_FILTER", "") == 0,
          "clear invalid Vulkan presentation filter option");
    CHECK(_putenv_s("RECOMP_VULKAN_PRESENT", "invalid") == 0,
          "set invalid Vulkan presentation option");
    result = bruteforce_vulkan_install(NULL);
    CHECK(result.status == BRUTEFORCE_RENDERER_STARTUP_INVALID_CONFIGURATION,
          "invalid Vulkan presentation option fails before startup");
    CHECK(!bruteforce_vulkan_test_installed(),
          "invalid Vulkan presentation option does not register");
    CHECK(_putenv_s("RECOMP_VULKAN_PRESENT", "") == 0,
          "clear invalid Vulkan presentation option");
    CHECK(_putenv_s("RECOMP_GPU_SCALE", "native") == 0 &&
          _putenv_s("RECOMP_GPU_OUTPUT", "100x100") == 0,
          "request a native output below the supported scale");
    result = bruteforce_vulkan_install(NULL);
    CHECK(result.status == BRUTEFORCE_RENDERER_STARTUP_INVALID_CONFIGURATION,
          "unsupported native output fails before Vulkan startup");
    CHECK(!bruteforce_vulkan_test_installed(),
          "unsupported native output does not register");
    CHECK(_putenv_s("RECOMP_GPU_OUTPUT", "") == 0, "clear native output");
    CHECK(_putenv_s("RECOMP_GPU_SCALE", "11") == 0,
          "request an out-of-range render scale");
    result = bruteforce_vulkan_install(NULL);
    CHECK(result.status == BRUTEFORCE_RENDERER_STARTUP_INVALID_CONFIGURATION,
          "invalid render scale fails before Vulkan startup");
    CHECK(_putenv_s("RECOMP_GPU_SCALE", "") == 0, "clear render scale");
    CHECK(_putenv_s("RECOMP_GPU_UPSCALE", "bicubic") == 0, "request an unknown upscale filter");
    result = bruteforce_vulkan_install(NULL);
    CHECK(result.status == BRUTEFORCE_RENDERER_STARTUP_INVALID_CONFIGURATION &&
          !bruteforce_vulkan_test_installed(),
          "invalid upscale filter fails before Vulkan startup");
    CHECK(_putenv_s("RECOMP_GPU_UPSCALE", "fsr1") == 0 &&
          _putenv_s("RECOMP_GPU_FSR_SHARPNESS", "3") == 0,
          "request an out-of-range FSR 1 sharpness");
    result = bruteforce_vulkan_install(NULL);
    CHECK(result.status == BRUTEFORCE_RENDERER_STARTUP_INVALID_CONFIGURATION &&
          !bruteforce_vulkan_test_installed(),
          "invalid FSR 1 sharpness fails before Vulkan startup");
    CHECK(_putenv_s("RECOMP_GPU_UPSCALE", "") == 0 &&
          _putenv_s("RECOMP_GPU_FSR_SHARPNESS", "") == 0, "clear upscale options");
    CHECK(_putenv_s("RECOMP_GPU_MIPS", "invalid") == 0,
          "set invalid mip option");
    result = bruteforce_vulkan_install(NULL);
    CHECK(result.status == BRUTEFORCE_RENDERER_STARTUP_INVALID_CONFIGURATION,
          "invalid mip option fails before Vulkan startup");
    CHECK(!bruteforce_vulkan_test_installed(),
          "invalid mip option does not register");
    CHECK(_putenv_s("RECOMP_GPU_MIPS", "0") == 0,
          "disable mip sampling for startup failure tests");
    CHECK(_putenv_s("BRUTEFORCE_VULKAN_TEST_FAIL", "loader") == 0,
          "set failure injection");
    result = bruteforce_vulkan_install(NULL);
    CHECK(result.status == BRUTEFORCE_RENDERER_STARTUP_UNAVAILABLE,
          "injected loader failure is unavailable");
    CHECK(!bruteforce_vulkan_test_installed(), "failed startup does not register");
    CHECK(_putenv_s("BRUTEFORCE_VULKAN_TEST_FAIL", "probe-pipeline") == 0,
          "set probe failure injection");
    result = bruteforce_vulkan_install(NULL);
    CHECK(result.status == BRUTEFORCE_RENDERER_STARTUP_INITIALIZATION_FAILED,
          "injected probe failure is an initialization failure");
    CHECK(!bruteforce_vulkan_test_installed(),
          "probe failure leaves no partial registration");
    CHECK(_putenv_s("BRUTEFORCE_VULKAN_TEST_FAIL", "graphics-pipeline") == 0,
          "set graphics pipeline failure injection");
    result = bruteforce_vulkan_install(NULL);
    CHECK(result.status == BRUTEFORCE_RENDERER_STARTUP_INITIALIZATION_FAILED,
          "graphics pipeline failure is an initialization failure");
    CHECK(!bruteforce_vulkan_test_installed(),
          "graphics pipeline failure rolls startup back");
    CHECK(_putenv_s("BRUTEFORCE_VULKAN_TEST_FAIL", "") == 0,
          "clear failure injection");
    CHECK(_putenv_s("RECOMP_GPU_MIPS", "1") == 0,
          "enable Vulkan mip sampling");
    CHECK(_putenv_s("RECOMP_GPU_VSH_VERIFY", "1") == 0,
          "enable Vulkan vertex-program verification");
    CHECK(_putenv_s("RECOMP_VULKAN_PRESENT", "1") == 0,
          "enable Vulkan presentation provider");
    CHECK(_putenv_s("RECOMP_PRESENT_VSYNC", "1") == 0,
          "enable FIFO Vulkan presentation");
    CHECK(_putenv_s("RECOMP_PRESENT_FILTER", "point") == 0,
          "enable point-filtered Vulkan presentation");
    result = bruteforce_vulkan_install(NULL);
    if (result.status == BRUTEFORCE_RENDERER_STARTUP_UNAVAILABLE) {
        fprintf(stderr, "SKIP: Vulkan unavailable at %s: %s\n",
                result.stage, result.reason);
        xbox_MemoryLayoutShutdown();
        return 77;
    }
    CHECK(result.status == BRUTEFORCE_RENDERER_STARTUP_SUCCESS, result.reason);
    CHECK(bruteforce_vulkan_test_installed(), "successful startup registers");
    CHECK(run_render_test(), "run Vulkan rendering fixture");
    CHECK(run_presentation_test(), "run Vulkan presentation fixture");
    CHECK(bruteforce_vulkan_test_validation_errors() == 0,
          "Vulkan validation reported no errors");
    bruteforce_vulkan_shutdown();
    CHECK(!bruteforce_vulkan_test_installed(), "shutdown removes registration");
    CHECK(_putenv_s("RECOMP_VULKAN_PRESENT", "") == 0,
          "disable Vulkan presentation provider");
    CHECK(_putenv_s("RECOMP_PRESENT_VSYNC", "") == 0,
          "clear Vulkan presentation pacing option");
    CHECK(_putenv_s("RECOMP_PRESENT_FILTER", "") == 0,
          "clear Vulkan presentation filter option");
    CHECK(_putenv_s("RECOMP_GPU_VSH_VERIFY", "") == 0,
          "clear Vulkan vertex-program verification");
    CHECK(_putenv_s("RECOMP_GPU_ZPASS", "async") == 0,
          "enable asynchronous Vulkan visibility reports");
    result = bruteforce_vulkan_install(NULL);
    CHECK(result.status == BRUTEFORCE_RENDERER_STARTUP_SUCCESS, result.reason);
    CHECK(run_async_visibility_test(),
          "run asynchronous Vulkan visibility fixture");
    CHECK(bruteforce_vulkan_test_validation_errors() == 0,
          "asynchronous Vulkan visibility reported no validation errors");
    bruteforce_vulkan_shutdown();
    CHECK(_putenv_s("RECOMP_GPU_ZPASS", "") == 0,
          "clear asynchronous Vulkan visibility reports");
    xbox_MemoryLayoutShutdown();
    CHECK(_putenv_s("RECOMP_GPU_MIPS", "") == 0,
          "clear Vulkan mip sampling");
    puts("Vulkan clear/draw/readback: ok");
    CHECK(run_child(xbe_path, "2", "--scaled", "scaled"),
          "run scaled Vulkan fixture");
    CHECK(run_child(xbe_path, "native", "--native", "native-scale"),
          "run native-scale Vulkan fixture");
    return 1;
}

int main(int argc, char **argv)
{
    int result;
    if (argc == 3 && strcmp(argv[2], "--scaled") == 0)
        result = run_scaled_tests(argv[1]);
    else if (argc == 3 && strcmp(argv[2], "--native") == 0)
        result = run_native_tests(argv[1]);
    else if (argc != 2) {
        fprintf(stderr, "usage: vulkan_test <synthetic.xbe> [--scaled|--native]\n");
        return 2;
    } else
        result = run_tests(argv[1]);
    if (result == 77)
        return 77;
    if (!result)
        return 1;
    return 0;
}
