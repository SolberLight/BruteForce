/*
 * Runs the production D3D11 resolve passes (render_scale_d3d11.c) on WARP so
 * the Vulkan presenter's box, Catmull-Rom and FSR 1 passes can be compared
 * with them on the same synthetic image.
 */
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gpu/d3d11_device_status.h"
#include "gpu/render_scale_d3d11.h"
#include "vulkan_filter_reference.h"

static ID3D11Device *s_device;
static ID3D11DeviceContext *s_context;

/* render_scale_d3d11.c reports device errors through the D3D11 backend. */
void gpu_d3d11_check_device(ID3D11Device *device, HRESULT result, const char *operation)
{
    (void)device;
    if (FAILED(result))
        fprintf(stderr, "[filter-reference] %s failed 0x%08lX\n", operation,
                (unsigned long)result);
}

static int create_device(void)
{
    static const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0 };
    /* BRUTEFORCE_VULKAN_FILTER_REFERENCE=hardware compares with the default
     * hardware adapter instead, which separates WARP precision from real
     * differences when diagnosing. */
    const char *reference = getenv("BRUTEFORCE_VULKAN_FILTER_REFERENCE");
    D3D_DRIVER_TYPE driver = reference && strcmp(reference, "hardware") == 0
                           ? D3D_DRIVER_TYPE_HARDWARE : D3D_DRIVER_TYPE_WARP;
    HRESULT hr;
    if (s_device)
        return 1;
    hr = D3D11CreateDevice(NULL, driver, NULL, 0, levels, 1,
                           D3D11_SDK_VERSION, &s_device, NULL, &s_context);
    if (FAILED(hr)) {
        fprintf(stderr, "[filter-reference] D3D11 reference device failed 0x%08lX\n",
                (unsigned long)hr);
        return 0;
    }
    if (!gpu_scale_gpu_init(s_device, s_context) || !gpu_scale_fsr1_init()) {
        vulkan_filter_reference_release();
        return 0;
    }
    return 1;
}

static int create_texture(uint32_t width, uint32_t height, DXGI_FORMAT format,
                          UINT bind, D3D11_USAGE usage, UINT cpu,
                          const void *pixels, ID3D11Texture2D **texture)
{
    D3D11_TEXTURE2D_DESC desc;
    D3D11_SUBRESOURCE_DATA data;
    memset(&desc, 0, sizeof desc);
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = format;
    desc.SampleDesc.Count = 1;
    desc.Usage = usage;
    desc.BindFlags = bind;
    desc.CPUAccessFlags = cpu;
    data.pSysMem = pixels;
    data.SysMemPitch = width * 4;
    data.SysMemSlicePitch = 0;
    return SUCCEEDED(ID3D11Device_CreateTexture2D(
        s_device, &desc, pixels ? &data : NULL, texture));
}

int vulkan_filter_reference(const uint32_t *source, uint32_t source_width,
                            uint32_t source_height, uint32_t target_width,
                            uint32_t target_height, enum GpuScaleBlitMode mode,
                            float sharpness, uint32_t *output)
{
    ID3D11Texture2D *source_texture = NULL, *target = NULL, *easu = NULL,
                    *staging = NULL;
    ID3D11ShaderResourceView *source_view = NULL, *easu_view = NULL;
    ID3D11RenderTargetView *target_view = NULL, *easu_target = NULL;
    D3D11_MAPPED_SUBRESOURCE mapped;
    uint32_t y;
    int ok = 0;

    if (!create_device())
        return 0;
    if (!create_texture(source_width, source_height, DXGI_FORMAT_B8G8R8A8_UNORM,
                        D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DEFAULT, 0,
                        source, &source_texture) ||
        !create_texture(target_width, target_height, DXGI_FORMAT_B8G8R8A8_UNORM,
                        D3D11_BIND_RENDER_TARGET, D3D11_USAGE_DEFAULT, 0, NULL,
                        &target) ||
        !create_texture(target_width, target_height, DXGI_FORMAT_B8G8R8A8_UNORM,
                        0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, NULL,
                        &staging) ||
        FAILED(ID3D11Device_CreateShaderResourceView(
            s_device, (ID3D11Resource *)source_texture, NULL, &source_view)) ||
        FAILED(ID3D11Device_CreateRenderTargetView(
            s_device, (ID3D11Resource *)target, NULL, &target_view)))
        goto done;
    if (mode == GPU_SCALE_BLIT_FSR1) {
        /* The R10G10B10A2 intermediate the D3D11 resolve uses. */
        if (!create_texture(target_width, target_height,
                            DXGI_FORMAT_R10G10B10A2_UNORM,
                            D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE,
                            D3D11_USAGE_DEFAULT, 0, NULL, &easu) ||
            FAILED(ID3D11Device_CreateRenderTargetView(
                s_device, (ID3D11Resource *)easu, NULL, &easu_target)) ||
            FAILED(ID3D11Device_CreateShaderResourceView(
                s_device, (ID3D11Resource *)easu, NULL, &easu_view)) ||
            !gpu_scale_fsr1(source_view, source_width, source_height,
                            easu_target, easu_view, target_view, target_width,
                            target_height, sharpness))
            goto done;
    } else if (!gpu_scale_blit(source_view, source_width, source_height,
                               target_view, target_width, target_height, mode)) {
        goto done;
    }
    ID3D11DeviceContext_CopyResource(s_context, (ID3D11Resource *)staging,
                                     (ID3D11Resource *)target);
    if (FAILED(ID3D11DeviceContext_Map(s_context, (ID3D11Resource *)staging, 0,
                                       D3D11_MAP_READ, 0, &mapped)))
        goto done;
    for (y = 0; y < target_height; ++y)
        memcpy(output + (size_t)y * target_width,
               (const uint8_t *)mapped.pData + (size_t)y * mapped.RowPitch,
               (size_t)target_width * 4);
    ID3D11DeviceContext_Unmap(s_context, (ID3D11Resource *)staging, 0);
    ok = 1;

done:
    if (easu_view) ID3D11ShaderResourceView_Release(easu_view);
    if (easu_target) ID3D11RenderTargetView_Release(easu_target);
    if (easu) ID3D11Texture2D_Release(easu);
    if (target_view) ID3D11RenderTargetView_Release(target_view);
    if (source_view) ID3D11ShaderResourceView_Release(source_view);
    if (staging) ID3D11Texture2D_Release(staging);
    if (target) ID3D11Texture2D_Release(target);
    if (source_texture) ID3D11Texture2D_Release(source_texture);
    if (!ok)
        fprintf(stderr, "[filter-reference] the D3D11 reference pass failed\n");
    return ok;
}

void vulkan_filter_reference_release(void)
{
    gpu_scale_gpu_release();
    if (s_context)
        ID3D11DeviceContext_Release(s_context);
    if (s_device)
        ID3D11Device_Release(s_device);
    s_context = NULL;
    s_device = NULL;
}
