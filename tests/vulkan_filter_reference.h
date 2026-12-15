/* The D3D11 resolve filters on WARP, as the reference for the Vulkan presenter. */
#ifndef BRUTEFORCE_VULKAN_FILTER_REFERENCE_H
#define BRUTEFORCE_VULKAN_FILTER_REFERENCE_H

#include <stdint.h>

#include "gpu/render_scale.h"

/*
 * Draws the BGRA source into a target_width x target_height BGRA image with
 * render_scale_d3d11.c's box, Catmull-Rom or FSR 1 pass, and reads it back
 * into output (target_width * target_height pixels). Returns 0 if WARP or
 * any resource is unavailable.
 */
int vulkan_filter_reference(const uint32_t *source, uint32_t source_width,
                            uint32_t source_height, uint32_t target_width,
                            uint32_t target_height, enum GpuScaleBlitMode mode,
                            float sharpness, uint32_t *output);
void vulkan_filter_reference_release(void);

#endif
