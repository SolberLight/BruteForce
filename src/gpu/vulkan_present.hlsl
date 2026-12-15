/*
 * Filters for the host-owned Vulkan presentation provider (vulkan_present.c).
 *
 * The box and Catmull-Rom passes are SPIR-V ports of the Blood Wake-derived
 * D3D11 resolves in render_scale_d3d11.c (MIT; THIRD_PARTY_NOTICES.md). EASU
 * and RCAS use AMD's unmodified FidelityFX-FSR 1.0.2 headers (MIT;
 * src/fidelityfx_fsr/NOTICE.md) through the same 32-bit path and the same
 * callbacks as the D3D11 shaders, so both backends draw the same filter.
 *
 * Every pass draws one full-screen triangle into a target of its own size.
 * The push constants are shared: the box and Catmull-Rom passes read con0 as
 * the source size and its reciprocal and con1 as the target's; EASU reads
 * con0-con3 from FsrEasuCon; RCAS reads con0 from FsrRcasCon and lim.xy, the
 * last texel of its source, which keeps border taps inside the image.
 */
struct PresentConstants {
    uint4 con0;
    uint4 con1;
    uint4 con2;
    uint4 con3;
    int4 lim;
};

[[vk::push_constant]] PresentConstants constants;
[[vk::binding(0, 0)]] Texture2D<float4> source_texture;
[[vk::binding(1, 0)]] SamplerState linear_clamp;

struct PresentInput {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

PresentInput present_vs(uint vertex_id : SV_VertexID)
{
    PresentInput output;
    float2 uv = float2((vertex_id << 1) & 2, vertex_id & 2);
    output.position = float4(uv * 2.0 - 1.0, 0.0, 1.0);
    output.uv = uv;
    return output;
}

float4 tap(float2 uv)
{
    return source_texture.SampleLevel(linear_clamp, uv, 0);
}

float4 present_box_ps(PresentInput input) : SV_Target
{
    float4 source_size = asfloat(constants.con0);
    float4 target_size = asfloat(constants.con1);
    float2 factor = source_size.xy * target_size.zw;
    int nx = clamp((int)ceil(factor.x / 2.0), 1, 4);
    int ny = clamp((int)ceil(factor.y / 2.0), 1, 4);
    float2 origin = input.uv - 0.5 * target_size.zw;
    float2 step = target_size.zw / float2(nx, ny);
    float4 color = 0.0;
    for (int y = 0; y < ny; ++y)
        for (int x = 0; x < nx; ++x)
            color += tap(origin + (float2(x, y) + 0.5) * step);
    return color / (nx * ny);
}

float4 present_catmull_ps(PresentInput input) : SV_Target
{
    float4 source_size = asfloat(constants.con0);
    float2 p = input.uv * source_size.xy;
    float2 t1 = floor(p - 0.5) + 0.5;
    float2 f = p - t1;
    float2 w0 = f * (-0.5 + f * (1 - 0.5 * f));
    float2 w1 = 1 + f * f * (-2.5 + 1.5 * f);
    float2 w2 = f * (0.5 + f * (2 - 1.5 * f));
    float2 w3 = f * f * (-0.5 + 0.5 * f);
    float2 w12 = w1 + w2;
    float2 t12 = (t1 + w2 / w12) * source_size.zw;
    float2 t0 = (t1 - 1) * source_size.zw;
    float2 t3 = (t1 + 2) * source_size.zw;
    float4 r = tap(float2(t0.x, t0.y)) * w0.x * w0.y
        + tap(float2(t12.x, t0.y)) * w12.x * w0.y
        + tap(float2(t3.x, t0.y)) * w3.x * w0.y
        + tap(float2(t0.x, t12.y)) * w0.x * w12.y
        + tap(float2(t12.x, t12.y)) * w12.x * w12.y
        + tap(float2(t3.x, t12.y)) * w3.x * w12.y
        + tap(float2(t0.x, t3.y)) * w0.x * w3.y
        + tap(float2(t12.x, t3.y)) * w12.x * w3.y
        + tap(float2(t3.x, t3.y)) * w3.x * w3.y;
    return max(r, 0);
}

#define A_GPU 1
#define A_HLSL 1
#include "ffx_a.h"
#define FSR_EASU_F 1
AF4 FsrEasuRF(AF2 p) { return source_texture.GatherRed(linear_clamp, p); }
AF4 FsrEasuGF(AF2 p) { return source_texture.GatherGreen(linear_clamp, p); }
AF4 FsrEasuBF(AF2 p) { return source_texture.GatherBlue(linear_clamp, p); }
#define FSR_RCAS_F 1
AF4 FsrRcasLoadF(ASU2 p)
{
    return source_texture.Load(int3(clamp(p, int2(0, 0), constants.lim.xy), 0));
}
void FsrRcasInputF(inout AF1 r, inout AF1 g, inout AF1 b) {}
#include "ffx_fsr1.h"

float4 present_easu_ps(PresentInput input) : SV_Target
{
    AF3 c;
    FsrEasuF(c, AU2(input.position.xy), constants.con0, constants.con1,
             constants.con2, constants.con3);
    return float4(c, 1);
}

float4 present_rcas_ps(PresentInput input) : SV_Target
{
    AF3 c;
    FsrRcasF(c.r, c.g, c.b, AU2(input.position.xy), constants.con0);
    return float4(c, 1);
}
