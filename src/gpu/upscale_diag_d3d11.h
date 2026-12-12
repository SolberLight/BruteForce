/*
 * Diagnostics for the D3D11 renderer's presented upscale, all off by default:
 *
 * RECOMP_GPU_UPSCALE_TIMING=1 brackets the shared-frame resolve with GPU
 * timestamp queries, read without waiting, and reports the mean and maximum
 * per filter in each periodic statistics line.
 *
 * RECOMP_GPU_UPSCALE_CAPTURE=<existing directory> writes, on every Nth
 * upscaled publish (RECOMP_GPU_UPSCALE_CAPTURE_EVERY, default 600) and at most
 * RECOMP_GPU_UPSCALE_CAPTURE_MAX times (default 16), the rendered source and
 * that same source upscaled by Catmull-Rom and by FSR 1, as 24-bit BMPs, and
 * appends a row to index.csv. Both filters run on one frame, so the pair is
 * matched by construction. A capture waits for the GPU and perturbs timing.
 */
#ifndef BRUTEFORCE_UPSCALE_DIAG_D3D11_H
#define BRUTEFORCE_UPSCALE_DIAG_D3D11_H

#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <stdint.h>

enum GpuUpscaleDiagPass {
    GPU_UPSCALE_DIAG_COPY,
    GPU_UPSCALE_DIAG_BOX,
    GPU_UPSCALE_DIAG_CATMULL,
    GPU_UPSCALE_DIAG_FSR1,
    GPU_UPSCALE_DIAG_PASSES
};

/* Strict parse at install; prints the reason and returns 0 on a bad value. */
int gpu_upscale_diag_parse(void);
int gpu_upscale_diag_capture_enabled(void);
int gpu_upscale_diag_timing_enabled(void);

/* Bracket one resolve. end() also collects finished earlier measurements. */
void gpu_upscale_diag_begin(ID3D11Device *device, ID3D11DeviceContext *context);
void gpu_upscale_diag_end(enum GpuUpscaleDiagPass pass, UINT source_width,
                          UINT source_height, UINT target_width, UINT target_height);
/* One statistics line covering the measurements since the last report. */
void gpu_upscale_diag_report(void);

/*
 * Called for each upscaled publish while the producer owns the shared frame.
 * When a capture is due, runs both filters into private targets and writes
 * them. Failures are reported and stop further captures; they never change
 * the presented frame.
 */
void gpu_upscale_diag_capture(ID3D11Device *device, ID3D11DeviceContext *context,
                              ID3D11Texture2D *source, ID3D11ShaderResourceView *source_srv,
                              UINT source_width, UINT source_height,
                              UINT target_width, UINT target_height,
                              float sharpness, enum GpuUpscaleDiagPass presented,
                              uint64_t frame_id);

#ifdef BRUTEFORCE_D3D11_TESTING
typedef struct GpuUpscaleDiagTestStats {
    unsigned measured[GPU_UPSCALE_DIAG_PASSES];
    double total_us[GPU_UPSCALE_DIAG_PASSES];
    unsigned captures, capture_failed;
} GpuUpscaleDiagTestStats;
void gpu_upscale_diag_test_stats(GpuUpscaleDiagTestStats *stats);
/* Waits for every outstanding timestamp measurement. */
void gpu_upscale_diag_test_drain(void);
#endif

#endif
