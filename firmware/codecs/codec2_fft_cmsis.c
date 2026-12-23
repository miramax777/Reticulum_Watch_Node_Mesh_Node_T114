/* Codec2's codec2_fft.c for the T114 (build-codecs.sh, with the platform's CMSIS-DSP).
 *
 * Codec2's own ARM variant (FDV_ARM_MATH) creates its real FFTs with
 * arm_rfft_fast_init_f32(), which refers to the tables of every size: 128 KB more flash
 * (21 Dec 2026). Mode 2400 uses 512-point FFTs only (FFT_ENC, FFT_DEC and the pitch
 * estimator's PE_FFT_SIZE), so only those are made here, from CMSIS's constant tables, the
 * way CMSIS 5.7.0's own arm_rfft_512_fast_init_f32() does; other sizes give NULL.
 * The rest is as in Codec2 1.2.0 (codec2_fft.c, LGPL 2.1). */
#include <stddef.h>
#include "arm_common_tables.h"
#include "arm_const_structs.h"
#include "codec2_fft.h"
#include "debug_alloc.h"

codec2_fft_cfg codec2_fft_alloc(int nfft, int inverse_fft, void* mem, size_t* lenmem) {
    (void)mem;
    (void)lenmem;
    if (nfft != 512) return NULL;
    codec2_fft_cfg cfg = MALLOC(sizeof(codec2_fft_struct));
    if (!cfg) return NULL;
    cfg->instance = &arm_cfft_sR_f32_len512;
    cfg->inverse = inverse_fft;
    return cfg;
}

codec2_fftr_cfg codec2_fftr_alloc(int nfft, int inverse_fft, void* mem, size_t* lenmem) {
    (void)mem;
    (void)lenmem;
    if (nfft != 512) return NULL;
    codec2_fftr_cfg cfg = MALLOC(sizeof(codec2_fftr_struct));
    if (!cfg) return NULL;
    cfg->instance = MALLOC(sizeof(arm_rfft_fast_instance_f32));
    if (!cfg->instance) {
        FREE(cfg);
        return NULL;
    }
    cfg->instance->Sint = arm_cfft_sR_f32_len256; /* a 512-point real FFT is a 256-point complex one */
    cfg->instance->fftLenRFFT = 512;
    cfg->instance->pTwiddleRFFT = (float32_t*)twiddleCoef_rfft_512;
    cfg->inverse = inverse_fft;
    return cfg;
}

void codec2_fft_free(codec2_fft_cfg cfg) { FREE(cfg); }

void codec2_fftr_free(codec2_fftr_cfg cfg) {
    if (cfg) FREE(cfg->instance);
    FREE(cfg);
}

void codec2_fft_inplace(codec2_fft_cfg cfg, codec2_fft_cpx* inout) {
    arm_cfft_f32(cfg->instance, (float*)inout, cfg->inverse, 1);
    if (cfg->inverse)
        arm_scale_f32((float*)inout, cfg->instance->fftLen, (float*)inout, cfg->instance->fftLen * 2);
}
