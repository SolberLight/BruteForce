/* Blood Wake-derived D3D11 full-screen render-scale resolves, and the FSR 1 upscale. */
#ifndef BRUTEFORCE_RENDER_SCALE_D3D11_H
#define BRUTEFORCE_RENDER_SCALE_D3D11_H

#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <stdint.h>

#include "render_scale.h"

int gpu_scale_gpu_init(ID3D11Device *device, ID3D11DeviceContext *context);
int gpu_scale_blit(ID3D11ShaderResourceView *source, UINT source_width, UINT source_height,
                   ID3D11RenderTargetView *target, UINT target_width, UINT target_height,
                   enum GpuScaleBlitMode mode);
/* Releases every resolve resource, so a later init may use another device. */
void gpu_scale_gpu_release(void);
/* FSR 1 needs gpu_scale_gpu_init first; its shaders compile only on request. */
int gpu_scale_fsr1_init(void);
/*
 * EASU from source into the target-sized intermediate, then RCAS into
 * target. sharpness is in stops, 0 (sharpest) to
 * GPU_UPSCALE_FSR1_MAX_SHARPNESS.
 */
int gpu_scale_fsr1(ID3D11ShaderResourceView *source, UINT source_width, UINT source_height,
                   ID3D11RenderTargetView *intermediate_rtv,
                   ID3D11ShaderResourceView *intermediate_srv,
                   ID3D11RenderTargetView *target, UINT target_width, UINT target_height,
                   float sharpness);
void gpu_scale_fsr1_constants(UINT source_width, UINT source_height,
                              UINT target_width, UINT target_height, float sharpness,
                              uint32_t easu[16], uint32_t rcas[4]);

#ifdef BRUTEFORCE_D3D11_TESTING
/* Arms one injected failure: an initialization stage, or a pass's constant
 * write (blit-constants, fsr1-easu-constants, fsr1-rcas-constants). */
void gpu_scale_test_fail_init(const char *stage);
#endif

#endif
