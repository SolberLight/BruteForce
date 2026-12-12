/* Presented-upscale timing and matched capture; see upscale_diag_d3d11.h. */
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "upscale_diag_d3d11.h"
#include "render_scale_d3d11.h"
#include "d3d11_device_status.h"

#define TIMING_SLOTS 8
#define DEFAULT_CAPTURE_EVERY 600u
#define DEFAULT_CAPTURE_MAX 16u

static const char *const s_pass_names[GPU_UPSCALE_DIAG_PASSES] = {
    "copy", "box", "catmull", "fsr1"
};

typedef struct {
    ID3D11Query *disjoint, *start, *stop;
    enum GpuUpscaleDiagPass pass;
    int pending, abandoned;
} TimingSlot;

typedef struct {
    unsigned n;
    double total_us, max_us;
    UINT source_width, source_height, target_width, target_height;
} PassStats;

static int s_timing, s_capture;
static char s_capture_dir[MAX_PATH];
static unsigned s_capture_every = DEFAULT_CAPTURE_EVERY, s_capture_max = DEFAULT_CAPTURE_MAX;
static unsigned s_capture_seen, s_capture_done;
static int s_capture_failed;

static ID3D11Device *s_device;
static ID3D11DeviceContext *s_context;
static TimingSlot s_slots[TIMING_SLOTS];
static unsigned s_next_slot;
static int s_open = -1;
static int s_timing_failed;
static unsigned s_untimed, s_disjoint;
static PassStats s_pass[GPU_UPSCALE_DIAG_PASSES];

#ifdef BRUTEFORCE_D3D11_TESTING
static GpuUpscaleDiagTestStats s_test;
#endif

static int parse_count(const char *name, unsigned low, unsigned high, unsigned *out)
{
    const char *value = getenv(name);
    char *end;
    unsigned long n;

    if (!value || !*value)
        return 1;
    errno = 0;
    n = strtoul(value, &end, 10);
    if (value[0] < '0' || value[0] > '9' || errno || *end || n < low || n > high) {
        fprintf(stderr, "[GPU-SCALE] %s must be a whole number from %u to %u\n",
                name, low, high);
        return 0;
    }
    *out = (unsigned)n;
    return 1;
}

int gpu_upscale_diag_parse(void)
{
    const char *timing = getenv("RECOMP_GPU_UPSCALE_TIMING");
    const char *capture = getenv("RECOMP_GPU_UPSCALE_CAPTURE");
    unsigned every = DEFAULT_CAPTURE_EVERY, max = DEFAULT_CAPTURE_MAX;
    DWORD attributes;

    if (timing && *timing && strcmp(timing, "0") != 0 && strcmp(timing, "1") != 0) {
        fprintf(stderr, "[GPU-SCALE] RECOMP_GPU_UPSCALE_TIMING must be 0 or 1\n");
        return 0;
    }
    if (!parse_count("RECOMP_GPU_UPSCALE_CAPTURE_EVERY", 1, 1000000, &every) ||
        !parse_count("RECOMP_GPU_UPSCALE_CAPTURE_MAX", 1, 1000, &max))
        return 0;
    if (capture && *capture) {
        attributes = GetFileAttributesA(capture);
        if (strlen(capture) >= sizeof s_capture_dir - 64 ||
            attributes == INVALID_FILE_ATTRIBUTES ||
            !(attributes & FILE_ATTRIBUTE_DIRECTORY)) {
            fprintf(stderr, "[GPU-SCALE] RECOMP_GPU_UPSCALE_CAPTURE must name an existing"
                            " directory\n");
            return 0;
        }
        strcpy(s_capture_dir, capture);
    }
    s_timing = timing && strcmp(timing, "1") == 0;
    s_capture = capture && *capture;
    s_capture_every = every;
    s_capture_max = max;
    if (s_timing)
        fprintf(stderr, "[GPU-SCALE] presented resolve GPU timing enabled\n");
    if (s_capture)
        fprintf(stderr, "[GPU-SCALE] upscale capture enabled: every %u upscaled publishes,"
                        " at most %u, into %s; captures wait for the GPU\n",
                s_capture_every, s_capture_max, s_capture_dir);
    return 1;
}

int gpu_upscale_diag_capture_enabled(void) { return s_capture; }
int gpu_upscale_diag_timing_enabled(void) { return s_timing; }

/* ---- timing -------------------------------------------------------------- */

static void release_slot(TimingSlot *slot)
{
    if (slot->stop) ID3D11Query_Release(slot->stop);
    if (slot->start) ID3D11Query_Release(slot->start);
    if (slot->disjoint) ID3D11Query_Release(slot->disjoint);
    memset(slot, 0, sizeof *slot);
}

static HRESULT create_queries(ID3D11Device *device, ID3D11Query **disjoint,
                              ID3D11Query **stamps, unsigned count)
{
    D3D11_QUERY_DESC desc;
    HRESULT hr;
    unsigned i;

    memset(&desc, 0, sizeof desc);
    desc.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
    hr = ID3D11Device_CreateQuery(device, &desc, disjoint);
    desc.Query = D3D11_QUERY_TIMESTAMP;
    for (i = 0; SUCCEEDED(hr) && i < count; ++i)
        hr = ID3D11Device_CreateQuery(device, &desc, &stamps[i]);
    gpu_d3d11_check_device(device, hr, "creating upscale timestamp queries");
    return hr;
}

/* S_OK with data, S_FALSE while the GPU has not reached it, or a failure. */
static HRESULT read_query(ID3D11Device *device, ID3D11DeviceContext *context,
                          ID3D11Query *query, void *data, UINT size, int wait)
{
    HRESULT hr;
    do {
        hr = gpu_d3d11_get_data(device, context, (ID3D11Asynchronous *)query, data, size,
                                wait ? 0 : D3D11_ASYNC_GETDATA_DONOTFLUSH,
                                "reading upscale timestamps");
    } while (wait && hr == S_FALSE);
    return hr;
}

/* Microseconds between two timestamps, or a negative value if unusable. */
static double read_interval(ID3D11Device *device, ID3D11DeviceContext *context,
                            ID3D11Query *disjoint, ID3D11Query *start, ID3D11Query *stop,
                            int wait, HRESULT *status)
{
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj;
    UINT64 t0 = 0, t1 = 0;
    HRESULT hr = read_query(device, context, disjoint, &dj, sizeof dj, wait);
    if (hr == S_OK)
        hr = read_query(device, context, start, &t0, sizeof t0, wait);
    if (hr == S_OK)
        hr = read_query(device, context, stop, &t1, sizeof t1, wait);
    *status = hr;
    if (hr != S_OK || dj.Disjoint || !dj.Frequency || t1 < t0)
        return -1.0;
    return (double)(t1 - t0) * 1e6 / (double)dj.Frequency;
}

static void record(enum GpuUpscaleDiagPass pass, double us)
{
    PassStats *stats = &s_pass[pass];
    stats->n++;
    stats->total_us += us;
    if (us > stats->max_us)
        stats->max_us = us;
#ifdef BRUTEFORCE_D3D11_TESTING
    s_test.measured[pass]++;
    s_test.total_us[pass] += us;
#endif
}

static void collect(int wait)
{
    unsigned i;
    for (i = 0; i < TIMING_SLOTS; ++i) {
        TimingSlot *slot = &s_slots[i];
        HRESULT hr;
        double us;
        if (!slot->pending)
            continue;
        us = read_interval(s_device, s_context, slot->disjoint, slot->start, slot->stop,
                           wait, &hr);
        if (hr == S_FALSE)
            continue;
        slot->pending = 0;
        if (slot->abandoned) {
            slot->abandoned = 0;
            continue;
        }
        if (us < 0.0)
            s_disjoint++;
        else
            record(slot->pass, us);
    }
}

static void close_open_slot(enum GpuUpscaleDiagPass pass, int abandoned)
{
    TimingSlot *slot = &s_slots[s_open];
    ID3D11DeviceContext_End(s_context, (ID3D11Asynchronous *)slot->stop);
    ID3D11DeviceContext_End(s_context, (ID3D11Asynchronous *)slot->disjoint);
    slot->pass = pass;
    slot->pending = 1;
    slot->abandoned = abandoned;
    s_next_slot = (unsigned)(s_open + 1) % TIMING_SLOTS;
    s_open = -1;
}

void gpu_upscale_diag_begin(ID3D11Device *device, ID3D11DeviceContext *context)
{
    TimingSlot *slot;
    unsigned i;

    if (!s_timing || s_timing_failed || !device || !context)
        return;
    if (device != s_device) {
        for (i = 0; i < TIMING_SLOTS; ++i)
            release_slot(&s_slots[i]);
        s_next_slot = 0;
        s_open = -1;
        s_device = device;
        s_context = context;
    }
    if (s_open >= 0)            /* a resolve that failed before end() */
        close_open_slot(GPU_UPSCALE_DIAG_COPY, 1);
    collect(0);
    slot = &s_slots[s_next_slot];
    if (slot->pending) {
        s_untimed++;
        return;
    }
    if (!slot->disjoint) {
        ID3D11Query *stamps[2] = {NULL, NULL};
        HRESULT hr = create_queries(device, &slot->disjoint, stamps, 2);
        slot->start = stamps[0];
        slot->stop = stamps[1];
        if (FAILED(hr)) {
            fprintf(stderr, "[GPU-SCALE] upscale timestamp queries failed 0x%08lX;"
                            " timing disabled\n", (unsigned long)hr);
            release_slot(slot);
            s_timing_failed = 1;
            return;
        }
    }
    ID3D11DeviceContext_Begin(context, (ID3D11Asynchronous *)slot->disjoint);
    ID3D11DeviceContext_End(context, (ID3D11Asynchronous *)slot->start);
    s_open = (int)s_next_slot;
}

void gpu_upscale_diag_end(enum GpuUpscaleDiagPass pass, UINT source_width,
                          UINT source_height, UINT target_width, UINT target_height)
{
    PassStats *stats;
    if (s_open < 0 || pass >= GPU_UPSCALE_DIAG_PASSES)
        return;
    stats = &s_pass[pass];
    stats->source_width = source_width;
    stats->source_height = source_height;
    stats->target_width = target_width;
    stats->target_height = target_height;
    close_open_slot(pass, 0);
}

void gpu_upscale_diag_report(void)
{
    char line[512];
    int used = 0, any = 0, i;

    if (!s_timing)
        return;
    if (s_device && !s_timing_failed)
        collect(0);
    for (i = 0; i < GPU_UPSCALE_DIAG_PASSES; ++i) {
        const PassStats *stats = &s_pass[i];
        if (!stats->n)
            continue;
        used += snprintf(line + used, sizeof line - (size_t)used,
                         "%s%s %ux%u->%ux%u n=%u mean %.1f us max %.1f us",
                         any ? "; " : "", s_pass_names[i], stats->source_width,
                         stats->source_height, stats->target_width, stats->target_height,
                         stats->n, stats->total_us / stats->n, stats->max_us);
        if (used >= (int)sizeof line)
            used = (int)sizeof line - 1;
        any = 1;
    }
    fprintf(stderr, "[GPU-SCALE] presented resolve GPU time: %s (%u untimed, %u disjoint)\n",
            any ? line : "none measured", s_untimed, s_disjoint);
    memset(s_pass, 0, sizeof s_pass);
    s_untimed = s_disjoint = 0;
}

/* ---- capture ------------------------------------------------------------- */

typedef struct {
    ID3D11Texture2D *texture, *staging;
    ID3D11RenderTargetView *rtv;
    ID3D11ShaderResourceView *srv;
} CaptureTarget;

static void release_target(CaptureTarget *target)
{
    if (target->srv) ID3D11ShaderResourceView_Release(target->srv);
    if (target->rtv) ID3D11RenderTargetView_Release(target->rtv);
    if (target->staging) ID3D11Texture2D_Release(target->staging);
    if (target->texture) ID3D11Texture2D_Release(target->texture);
    memset(target, 0, sizeof *target);
}

static HRESULT create_staging(ID3D11Device *device, UINT width, UINT height,
                              ID3D11Texture2D **staging)
{
    D3D11_TEXTURE2D_DESC td;
    memset(&td, 0, sizeof td);
    td.Width = width;
    td.Height = height;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_STAGING;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    return ID3D11Device_CreateTexture2D(device, &td, NULL, staging);
}

/* An output target read back through staging, or an intermediate sampled by RCAS. */
static HRESULT create_target(ID3D11Device *device, UINT width, UINT height, DXGI_FORMAT format,
                             int readable, CaptureTarget *target)
{
    D3D11_TEXTURE2D_DESC td;
    HRESULT hr;

    memset(target, 0, sizeof *target);
    memset(&td, 0, sizeof td);
    td.Width = width;
    td.Height = height;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = format;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | (readable ? 0 : D3D11_BIND_SHADER_RESOURCE);
    hr = ID3D11Device_CreateTexture2D(device, &td, NULL, &target->texture);
    if (SUCCEEDED(hr))
        hr = ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)target->texture,
                                                 NULL, &target->rtv);
    if (SUCCEEDED(hr) && !readable)
        hr = ID3D11Device_CreateShaderResourceView(device, (ID3D11Resource *)target->texture,
                                                   NULL, &target->srv);
    if (SUCCEEDED(hr) && readable)
        hr = create_staging(device, width, height, &target->staging);
    return hr;
}

static void put16(unsigned char *p, unsigned v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); }
static void put32(unsigned char *p, uint32_t v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

/* Bottom-up 24-bit BMP from a mapped B8G8R8A8 staging texture. */
static int write_bmp(const char *path, ID3D11Device *device, ID3D11DeviceContext *context,
                     ID3D11Texture2D *staging, UINT width, UINT height)
{
    D3D11_MAPPED_SUBRESOURCE mapped;
    unsigned char header[54], *row;
    size_t stride = ((size_t)width * 3 + 3) & ~(size_t)3;
    FILE *file;
    HRESULT hr;
    UINT x, y;
    int ok;

    hr = ID3D11DeviceContext_Map(context, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0,
                                 &mapped);
    gpu_d3d11_check_device(device, hr, "mapping upscale capture");
    if (FAILED(hr)) {
        fprintf(stderr, "[GPU-SCALE] mapping upscale capture failed 0x%08lX\n",
                (unsigned long)hr);
        return 0;
    }
    row = (unsigned char *)calloc(1, stride);
    file = row ? fopen(path, "wb") : NULL;
    ok = file != NULL;
    if (ok) {
        memset(header, 0, sizeof header);
        header[0] = 'B';
        header[1] = 'M';
        put32(header + 2, (uint32_t)(sizeof header + stride * height));
        put32(header + 10, sizeof header);
        put32(header + 14, 40);
        put32(header + 18, width);
        put32(header + 22, height);
        put16(header + 26, 1);
        put16(header + 28, 24);
        put32(header + 34, (uint32_t)(stride * height));
        ok = fwrite(header, sizeof header, 1, file) == 1;
        for (y = height; ok && y-- > 0;) {
            const unsigned char *src = (const unsigned char *)mapped.pData +
                                       (size_t)y * mapped.RowPitch;
            for (x = 0; x < width; ++x) {
                row[x * 3 + 0] = src[x * 4 + 0];
                row[x * 3 + 1] = src[x * 4 + 1];
                row[x * 3 + 2] = src[x * 4 + 2];
            }
            ok = fwrite(row, stride, 1, file) == 1;
        }
        ok = fclose(file) == 0 && ok;
    }
    ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)staging, 0);
    free(row);
    if (!ok)
        fprintf(stderr, "[GPU-SCALE] writing upscale capture %s failed\n", path);
    return ok;
}

static int append_index(unsigned index, uint64_t frame_id, UINT sw, UINT sh, UINT tw, UINT th,
                        float sharpness, enum GpuUpscaleDiagPass presented,
                        double catmull_us, double fsr_us)
{
    char path[MAX_PATH];
    DWORD attributes;
    FILE *file;
    int ok;

    snprintf(path, sizeof path, "%s\\index.csv", s_capture_dir);
    attributes = GetFileAttributesA(path);
    file = fopen(path, "a");
    if (!file)
        return 0;
    if (attributes == INVALID_FILE_ATTRIBUTES)
        fputs("capture,frame_id,source_width,source_height,output_width,output_height,"
              "presented,fsr_sharpness,catmull_us,fsr1_us\n", file);
    fprintf(file, "%u,%llu,%u,%u,%u,%u,%s,%.2f,%.1f,%.1f\n", index,
            (unsigned long long)frame_id, sw, sh, tw, th, s_pass_names[presented], sharpness,
            catmull_us, fsr_us);
    ok = !ferror(file);
    return fclose(file) == 0 && ok;
}

static int capture_once(ID3D11Device *device, ID3D11DeviceContext *context,
                        ID3D11Texture2D *source, ID3D11ShaderResourceView *source_srv,
                        UINT sw, UINT sh, UINT tw, UINT th, float sharpness,
                        enum GpuUpscaleDiagPass presented, uint64_t frame_id)
{
    D3D11_TEXTURE2D_DESC sd;
    CaptureTarget catmull, fsr, mid;
    ID3D11Texture2D *source_staging = NULL;
    ID3D11Query *disjoint = NULL, *stamps[3] = {NULL, NULL, NULL};
    double catmull_us = -1.0, fsr_us = -1.0;
    char path[MAX_PATH];
    unsigned index = s_capture_done + 1;
    HRESULT hr, status;
    int ok = 0;

    memset(&catmull, 0, sizeof catmull);
    memset(&fsr, 0, sizeof fsr);
    memset(&mid, 0, sizeof mid);
    ID3D11Texture2D_GetDesc(source, &sd);
    if (sd.Format != DXGI_FORMAT_B8G8R8A8_UNORM || sd.SampleDesc.Count != 1 ||
        sd.Width < sw || sd.Height < sh) {
        fprintf(stderr, "[GPU-SCALE] upscale capture needs a single-sample B8G8R8A8 source\n");
        return 0;
    }
    hr = create_target(device, tw, th, DXGI_FORMAT_B8G8R8A8_UNORM, 1, &catmull);
    if (SUCCEEDED(hr))
        hr = create_target(device, tw, th, DXGI_FORMAT_B8G8R8A8_UNORM, 1, &fsr);
    if (SUCCEEDED(hr))
        hr = create_target(device, tw, th, DXGI_FORMAT_R10G10B10A2_UNORM, 0, &mid);
    if (SUCCEEDED(hr))
        hr = create_staging(device, sw, sh, &source_staging);
    if (SUCCEEDED(hr))
        hr = create_queries(device, &disjoint, stamps, 3);
    gpu_d3d11_check_device(device, hr, "creating upscale capture resources");
    if (FAILED(hr)) {
        fprintf(stderr, "[GPU-SCALE] upscale capture resources failed 0x%08lX\n",
                (unsigned long)hr);
        goto done;
    }
    ID3D11DeviceContext_Begin(context, (ID3D11Asynchronous *)disjoint);
    ID3D11DeviceContext_End(context, (ID3D11Asynchronous *)stamps[0]);
    ok = gpu_scale_blit(source_srv, sw, sh, catmull.rtv, tw, th, GPU_SCALE_BLIT_CATMULL_ROM);
    ID3D11DeviceContext_End(context, (ID3D11Asynchronous *)stamps[1]);
    ok = ok && gpu_scale_fsr1(source_srv, sw, sh, mid.rtv, mid.srv, fsr.rtv, tw, th, sharpness);
    ID3D11DeviceContext_End(context, (ID3D11Asynchronous *)stamps[2]);
    ID3D11DeviceContext_End(context, (ID3D11Asynchronous *)disjoint);
    if (!ok) {
        fprintf(stderr, "[GPU-SCALE] upscale capture passes failed\n");
        goto done;
    }
    {
        D3D11_BOX box;
        box.left = box.top = box.front = 0;
        box.right = sw;
        box.bottom = sh;
        box.back = 1;
        ID3D11DeviceContext_CopySubresourceRegion(context, (ID3D11Resource *)source_staging,
                                                  0, 0, 0, 0, (ID3D11Resource *)source, 0, &box);
    }
    ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)catmull.staging,
                                     (ID3D11Resource *)catmull.texture);
    ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)fsr.staging,
                                     (ID3D11Resource *)fsr.texture);
    catmull_us = read_interval(device, context, disjoint, stamps[0], stamps[1], 1, &status);
    fsr_us = read_interval(device, context, disjoint, stamps[1], stamps[2], 1, &status);
    snprintf(path, sizeof path, "%s\\up%04u-f%llu-source.bmp", s_capture_dir, index,
             (unsigned long long)frame_id);
    ok = write_bmp(path, device, context, source_staging, sw, sh);
    snprintf(path, sizeof path, "%s\\up%04u-f%llu-catmull.bmp", s_capture_dir, index,
             (unsigned long long)frame_id);
    ok = ok && write_bmp(path, device, context, catmull.staging, tw, th);
    snprintf(path, sizeof path, "%s\\up%04u-f%llu-fsr1.bmp", s_capture_dir, index,
             (unsigned long long)frame_id);
    ok = ok && write_bmp(path, device, context, fsr.staging, tw, th);
    ok = ok && append_index(index, frame_id, sw, sh, tw, th, sharpness, presented,
                            catmull_us, fsr_us);
    if (ok)
        fprintf(stderr, "[GPU-SCALE] upscale capture %u: frame %llu, %ux%u -> %ux%u,"
                        " Catmull-Rom %.1f us, FSR 1 %.1f us\n", index,
                (unsigned long long)frame_id, sw, sh, tw, th, catmull_us, fsr_us);
done:
    if (stamps[2]) ID3D11Query_Release(stamps[2]);
    if (stamps[1]) ID3D11Query_Release(stamps[1]);
    if (stamps[0]) ID3D11Query_Release(stamps[0]);
    if (disjoint) ID3D11Query_Release(disjoint);
    if (source_staging) ID3D11Texture2D_Release(source_staging);
    release_target(&mid);
    release_target(&fsr);
    release_target(&catmull);
    return ok;
}

void gpu_upscale_diag_capture(ID3D11Device *device, ID3D11DeviceContext *context,
                              ID3D11Texture2D *source, ID3D11ShaderResourceView *source_srv,
                              UINT source_width, UINT source_height,
                              UINT target_width, UINT target_height,
                              float sharpness, enum GpuUpscaleDiagPass presented,
                              uint64_t frame_id)
{
    if (!s_capture || s_capture_failed || s_capture_done >= s_capture_max ||
        !device || !context || !source || !source_srv)
        return;
    if (++s_capture_seen % s_capture_every)
        return;
    if (capture_once(device, context, source, source_srv, source_width, source_height,
                     target_width, target_height, sharpness, presented, frame_id)) {
        s_capture_done++;
#ifdef BRUTEFORCE_D3D11_TESTING
        s_test.captures++;
#endif
        if (s_capture_done == s_capture_max)
            fprintf(stderr, "[GPU-SCALE] upscale capture limit %u reached\n", s_capture_max);
    } else {
        s_capture_failed = 1;
#ifdef BRUTEFORCE_D3D11_TESTING
        s_test.capture_failed++;
#endif
        fprintf(stderr, "[GPU-SCALE] upscale capture %u failed; no further captures\n",
                s_capture_done + 1);
    }
}

#ifdef BRUTEFORCE_D3D11_TESTING
void gpu_upscale_diag_test_stats(GpuUpscaleDiagTestStats *stats)
{
    *stats = s_test;
}

void gpu_upscale_diag_test_drain(void)
{
    if (s_device && !s_timing_failed)
        collect(1);
}
#endif
