// The engine's output rate and every constant that depends on it, in one place.
// SD_RATE 48000 (Sample Drum, the default) keeps the literals the engine was tuned and tested with,
// so its sound stays the same bit for bit (tests/golden_test.c). Another rate gets the same times
// and frequencies, computed from the same definitions (SLOPLER on the FM-1: 44100).
#ifndef SD_RATE_H
#define SD_RATE_H

#ifndef SD_RATE
#define SD_RATE 48000
#endif

// the square root the effects use: the FPU's instruction where there is one (Sample Drum's Cortex-M4F); a target
// without one (the FM-1: no libm either) sets SD_SQRTF sd_sqrtf_soft, a seed and three Newton steps (rel 2e-7)
#ifndef SD_SQRTF
#define SD_SQRTF __builtin_sqrtf
#endif
static inline __attribute__((always_inline)) float sd_sqrtf_soft(float x) {
    if (!(x > 0.0f)) return 0.0f;
    union { float f; unsigned int u; } b = {x};
    b.u = 0x5F375A86u - (b.u >> 1);                       // 1 / sqrt(x), seeded
    float y = b.f, h = 0.5f * x;
    y = y * (1.5f - h * y * y);
    y = y * (1.5f - h * y * y);
    y = y * (1.5f - h * y * y);
    return x * y;
}

// the delay line's length in samples (Sample Drum: 2.73 s at 48 kHz, in SDRAM; a target with less RAM gives less)
#ifndef SD_DELAY_MAX
#define SD_DELAY_MAX 131072
#endif

#define SD_RATE_MS ((float)SD_RATE / 1000.0f)     // samples per millisecond (the delay's time; a division: exact)
#define SD_RATE2_MS ((float)SD_RATE / 2000.0f)    // the same at half rate (the reverb's pre-delay)
#define SD_FADE_FRAMES (SD_RATE / 500)            // 2 ms
#define SD_GAP_MIN (SD_RATE / 100)                // 10 ms: the shortest gap between hits that sets the unit

#if SD_RATE == 48000
#define SD_K_SMOOTH 0.00416f                      // one pole, ~5 ms
#define SD_K_LOG2_1MS (-0.0060141f)               // log2(1 - SMOOTH)
#define SD_K_GLIDE 0.000208f                      // ~100 ms
#define SD_K_LOG2_1MG (-0.00030010f)              // log2(1 - GLIDE)
#define SD_K_TONE_A 0.0510f                       // one pole low pass at 800 Hz, at 2x the rate
#define SD_K_DC 0.9975f                           // DC blocker, ~38 Hz at 2x the rate
#define SD_K_HP60 0.00782f                        // 1 - exp(-2 pi 60 / rate)
#define SD_K_LFO1 1.309e-4f                       // reverb tank LFOs at half rate: ~0.5 Hz
#define SD_K_LFO2 8.12e-5f                        //   and ~0.31 Hz
#define SD_PRE_INIT 480                           // 20 ms pre-delay at half rate
#elif SD_RATE == 44100
#define SD_K_SMOOTH 0.004525f
#define SD_K_LOG2_1MS (-0.0065428f)
#define SD_K_GLIDE 0.00022673f
#define SD_K_LOG2_1MG (-0.00032714f)
#define SD_K_TONE_A 0.055397f
#define SD_K_DC 0.997293f
#define SD_K_HP60 0.008512f
#define SD_K_LFO1 1.42476e-4f
#define SD_K_LFO2 8.8392e-5f
#define SD_PRE_INIT 441
#else
#error "sdcore: SD_RATE 48000 or 44100 (add the constants for another rate here)"
#endif

#endif
