// Polyphase IIR halfband filters (Laurent de Soras' HIIR design, tools/hiir.py): 2x up and down
// sampling for the oversampled drive / fold (engine/fx.c) and the 24 kHz reverb (engine/space.c).
#ifndef SD_HB_H
#define SD_HB_H
#include "engine.h"

// halfband stage 1, 48 <-> 96 kHz: tools/hiir.py 8 0.0417
static const float kHB1[SD_HB1] = {
    3.9713510853e-02f, 1.4738241253e-01f, 2.9535282869e-01f, 4.5400221644e-01f,
    6.0265481706e-01f, 7.3267180543e-01f, 8.4526687477e-01f, 9.4828091803e-01f,
};
// the lighter halfband (tools/hiir.py 6 0.1): -104 dB, flat to 0.2 fs (19.2 kHz at 2x48, 9.6 kHz
// at 48 -> 24): drive / fold and the 24 kHz reverb (measured cheaper on the module)
#define SD_HB6 6
static const float kHB6[SD_HB6] = {
    3.9151597734e-02f, 1.4737711360e-01f, 3.0264684833e-01f, 4.8246854277e-01f, 6.7461591855e-01f, 8.8300502577e-01f,
};
// halfband stage 2, 96 <-> 192 kHz: 4 coefficients, transition 0.27
static const float kHB2[SD_HB2] = { 4.0341222658e-02f, 1.6379193172e-01f, 3.8282159256e-01f, 7.3875012537e-01f };

// one pass through the two allpass chains (even stages on a, odd on b)
SD_HOT static inline void hb_stages(const float *c, int n, float *mx, float *my, float *a, float *b) {
    for (int k = 0; k < n; k += 2) {
        float t = (*a - my[k]) * c[k] + mx[k]; mx[k] = *a; my[k] = t; *a = t;
        t = (*b - my[k + 1]) * c[k + 1] + mx[k + 1]; mx[k + 1] = *b; my[k + 1] = t; *b = t;
    }
}
SD_HOT static inline void up(const float *c, int n, float *mx, float *my, float x, float *o0, float *o1) {
    float a = x, b = x; hb_stages(c, n, mx, my, &a, &b); *o0 = a; *o1 = b;
}
SD_HOT static inline float down(const float *c, int n, float *mx, float *my, float x0, float x1) {
    float a = x1, b = x0; hb_stages(c, n, mx, my, &a, &b); return 0.5f * (a + b);
}

#endif
