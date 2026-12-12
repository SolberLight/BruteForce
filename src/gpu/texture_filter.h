#ifndef BRUTEFORCE_GPU_TEXTURE_FILTER_H
#define BRUTEFORCE_GPU_TEXTURE_FILTER_H

#include <stdint.h>

enum {
    GPU_SAMPLER_UNKNOWN_MIN = 1u,
    GPU_SAMPLER_UNKNOWN_MAG = 2u,
    GPU_SAMPLER_CONVOLUTION = 4u,
    GPU_SAMPLER_BIAS_CLAMPED = 8u,
    GPU_SAMPLER_LOD_RANGE = 16u
};

typedef enum GpuTextureFilterMode {
    GPU_TEXTURE_FILTER_POINT,
    GPU_TEXTURE_FILTER_LINEAR
} GpuTextureFilterMode;

typedef struct GpuTextureFilterState {
    GpuTextureFilterMode min_filter;
    GpuTextureFilterMode mag_filter;
    GpuTextureFilterMode mip_filter;
    float min_lod;
    float max_lod;
    float lod_bias;
    unsigned max_anisotropy;
} GpuTextureFilterState;

/* Census classes for one sampled texture binding (diagnostics only). */
enum {
    GPU_MIP_DECLARED = 1u,   /* the format declares more than one level */
    GPU_MIP_FILTERED = 2u,   /* the minification filter selects mip levels */
    GPU_MIP_REACHABLE = 4u,  /* declared, filtered, and CONTROL0 allows LOD > 0 */
    GPU_MIP_SAMPLED = 8u     /* reachable and a lower uploaded level is exposed */
};

/* Classifies a binding from the title's filter and CONTROL0 words, its
 * declared level count and the level count the back end exposes. It does
 * not depend on the mip switch and says nothing about the LOD a pixel
 * actually selects. */
unsigned gpu_texture_mip_census(uint32_t filter, uint32_t control0,
                                unsigned declared_levels, unsigned exposed_levels);

unsigned gpu_texture_filter_state(GpuTextureFilterState *state,
                                  uint32_t filter, uint32_t control0,
                                  unsigned levels, int enable_mips,
                                  int enable_aniso);

#endif
