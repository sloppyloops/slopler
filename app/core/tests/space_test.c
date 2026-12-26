// Delay and reverb, measured: echo timing and feedback, stability at the limits, RT60 against
// SIZE, damping, pre-delay, spillover, clickless time changes.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../engine/engine.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d ", __func__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
#define INFO(...) do { printf("  "); printf(__VA_ARGS__); printf("\n"); } while (0)

static float *mem;
static sd_space sp;
static sd_params p;
#define SEC 48000
static float y[30 * SEC];

static void fresh(void) { sd_defaults(&p); sd_space_init(&sp, mem); }
static void settle(void) { for (int i = 0; i < 2 * SEC; i++) sd_space_process(&sp, &p, 0); }   // smoothers and glides reach their targets
// impulse response (input: one sample of 1.0), n samples
static void impulse(int n) { for (int i = 0; i < n; i++) y[i] = sd_space_process(&sp, &p, i == 0 ? 1.0f : 0.0f); }

static void t_delay_echoes(void) {
    fresh(); p.delay_on = 1; p.delay_ms = 250; p.delay_fb = 0.5f; p.delay_mix = 0.5f; p.delay_tone = 1;
    settle(); impulse(SEC);
    int pk[3] = {0}; float pv[3] = {0};
    for (int k = 0; k < 3; k++) for (int i = (k + 1) * 12000 - 200; i < (k + 1) * 12000 + 200; i++) if (fabsf(y[i]) > pv[k]) { pv[k] = fabsf(y[i]); pk[k] = i; }
    INFO("echoes at %d, %d, %d samples (expect 12000, 24000, 36000), levels %.3f %.3f %.3f", pk[0], pk[1], pk[2], pv[0], pv[1], pv[2]);
    CHECK(pk[0] == 12000 && pk[1] == 24000 && pk[2] == 36000, "echoes exactly every 250 ms");
    CHECK(fabsf(y[0] - 1.0f) < 1e-6f, "dry passes at mix 50 %%");
    // feedback ratio with a 1 kHz burst (a one-sample pulse is smeared by the loop's low pass)
    fresh(); p.delay_on = 1; p.delay_ms = 250; p.delay_fb = 0.5f; p.delay_mix = 0.5f; p.delay_tone = 1;
    settle();
    for (int i = 0; i < SEC; i++) y[i] = sd_space_process(&sp, &p, i < 480 ? 0.5f * (float)sin(2 * M_PI * 1000 * i / SEC) : 0);
    float e[3] = {0}; for (int k = 0; k < 3; k++) for (int i = (k + 1) * 12000; i < (k + 1) * 12000 + 480; i++) if (fabsf(y[i]) > e[k]) e[k] = fabsf(y[i]);
    float r1 = e[1] / e[0], r2 = e[2] / e[1];
    INFO("1 kHz burst: echo ratios %.3f %.3f (feedback 50 %%)", r1, r2);
    CHECK(fabsf(r1 - 0.5f) < 0.04f && fabsf(r2 - 0.5f) < 0.04f, "each echo = feedback x the last");
    // dark tone: echoes lose highs (peak lower, smeared)
    fresh(); p.delay_on = 1; p.delay_ms = 250; p.delay_fb = 0.5f; p.delay_mix = 0.5f; p.delay_tone = 0;
    settle(); impulse(SEC);
    float d2 = 0; for (int i = 24000 - 200; i < 24000 + 400; i++) if (fabsf(y[i]) > d2) d2 = fabsf(y[i]);
    CHECK(d2 < pv[1] * 0.5f, "tone 0 darkens the repeats (2nd echo peak %.3f vs %.3f bright)", d2, pv[1]);
}

static void t_delay_stable(void) {
    // max feedback, loud input for 1 s, then 29 s of silence: never blows up, dies down
    fresh(); p.delay_on = 1; p.delay_ms = 37; p.delay_fb = 0.95f; p.delay_mix = 1; p.delay_tone = 1;
    float peak = 0, tail = 0;
    for (int i = 0; i < 30 * SEC; i++) {
        float x = i < SEC ? 0.9f * (float)sin(i * 0.07) : 0;
        float o = sd_space_process(&sp, &p, x);
        if (fabsf(o) > peak) peak = fabsf(o);
        if (i > 29 * SEC && fabsf(o) > tail) tail = fabsf(o);
        if (!(o == o)) { CHECK(0, "NaN at %d", i); return; }
    }
    INFO("delay 95 %% feedback: peak %.2f, last second %.2g", peak, tail);
    CHECK(peak < 2.5f, "bounded");
    CHECK(tail < 1e-3f, "dies away");
}

static void t_delay_glide(void) {
    // TIME turned slowly, then jumped: the pitch glides (tape), the waveform never jumps.
    // A click is a break in the curve: the second difference, which for a sine of amplitude A at
    // frequency f is A (2 pi f / fs)^2 even when the glide shifts the pitch a few octaves.
    fresh(); p.delay_on = 1; p.delay_ms = 100; p.delay_fb = 0.3f; p.delay_mix = 1; p.delay_tone = 1;
    float y1 = 0, y2 = 0, worst = 0;
    for (int i = 0; i < 5 * SEC; i++) {
        if (i >= SEC && i < 2 * SEC) p.delay_ms = 100 + 600 * (float)(i - SEC) / SEC;   // a 1 s knob turn
        if (i == 3 * SEC) p.delay_ms = 40;                                                // a jump
        float o = sd_space_process(&sp, &p, 0.5f * (float)sin(2 * M_PI * 220 * i / SEC));
        float d2 = fabsf(o - 2 * y1 + y2); y2 = y1; y1 = o;
        if (i > SEC / 2 && d2 > worst) worst = d2;
    }
    INFO("time turned and jumped: largest curve break %.4f (a click would be ~0.1-1)", worst);
    CHECK(worst < 0.03f, "no clicks while TIME moves (the pitch glides instead)");
}

static void t_spillover(void) {
    fresh(); p.delay_on = 1; p.delay_ms = 100; p.delay_fb = 0.5f; p.delay_mix = 0.5f;
    settle();
    sd_space_process(&sp, &p, 1.0f);
    for (int i = 1; i < 2400; i++) sd_space_process(&sp, &p, 0);
    p.delay_on = 0;                                        // off after the hit, before its echo
    float echo = 0; for (int i = 2400; i < 7000; i++) { float o = sd_space_process(&sp, &p, 0); if (fabsf(o) > echo) echo = fabsf(o); }
    CHECK(echo > 0.2f, "switched off: the echo still rings out (%.3f)", echo);
    float later = 0; for (int i = 0; i < 4800; i++) { float o = sd_space_process(&sp, &p, i == 0 ? 1.0f : 0); if (i > 100 && fabsf(o) > later) later = fabsf(o); }
    CHECK(later < 0.3f, "but new input is not sent (%.3f)", later);
}

// RT60 from the Schroeder backward integral of an impulse response (fit -5 .. -35 dB)
static double rt60(const float *h, int n) {
    double *e = malloc(sizeof(double) * n), acc = 0;
    for (int i = n - 1; i >= 0; i--) { acc += (double)h[i] * h[i]; e[i] = acc; }
    int a = -1, b = -1;
    for (int i = 0; i < n; i++) { double d = 10 * log10(e[i] / e[0] + 1e-30); if (a < 0 && d < -5) a = i; if (b < 0 && d < -35) { b = i; break; } }
    free(e);
    if (a < 0 || b < 0) return -1;
    return (double)(b - a) / SEC * 60.0 / 30.0;
}
static void onepole(float *h, int n, float a, int high) { float s = 0; for (int i = 0; i < n; i++) { s += (h[i] - s) * a; h[i] = high ? h[i] - s : s; } }

static void t_reverb(void) {
    double last = 0; int mono = 1;
    printf("  reverb RT60 by SIZE:");
    for (int k = 0; k <= 4; k++) {
        fresh(); p.reverb_on = 1; p.rv_size = k * 0.25f; p.rv_damp = 0.2f; p.rv_pre_ms = 0; p.rv_mix = 1;
        settle(); impulse(25 * SEC);
        double t = rt60(y, 25 * SEC);
        printf(" %d%%=%.2fs", k * 25, t);
        if (t <= last) mono = 0;
        last = t;
    }
    printf("\n");
    CHECK(mono, "RT60 grows with SIZE");
    CHECK(last > 10 && last < 20, "largest size is long but finite (%.1f s)", last);
    // damping: highs decay faster than lows
    fresh(); p.reverb_on = 1; p.rv_size = 0.75f; p.rv_damp = 0.8f; p.rv_pre_ms = 0; p.rv_mix = 1;
    settle(); impulse(12 * SEC);
    static float lo[12 * SEC], hi[12 * SEC];
    memcpy(lo, y, sizeof lo); memcpy(hi, y, sizeof hi);
    onepole(lo, 12 * SEC, 0.026f, 0);                    // < ~200 Hz
    onepole(hi, 12 * SEC, 0.48f, 1);                     // > ~5 kHz
    double tl = rt60(lo, 12 * SEC), th = rt60(hi, 12 * SEC);
    INFO("damping 80 %%: RT60 lows %.2f s, highs %.2f s", tl, th);
    CHECK(th < tl * 0.7, "damping makes the highs die first");
    // pre-delay
    fresh(); p.reverb_on = 1; p.rv_size = 0.5f; p.rv_pre_ms = 100; p.rv_mix = 1;
    settle(); impulse(SEC);
    int first = -1; for (int i = 0; i < SEC; i++) if (fabsf(y[i]) > 1e-4f) { first = i; break; }
    INFO("pre-delay 100 ms: first reverb output at %.1f ms", first / 48.0);
    CHECK(first >= 4800 && first < 4800 + 1500, "pre-delay holds the reverb back");
    // max size, loud input, stays bounded and decays
    fresh(); p.reverb_on = 1; p.rv_size = 1; p.rv_damp = 0; p.rv_mix = 1;
    float peak = 0, tail = 0;
    for (int i = 0; i < 30 * SEC; i++) {
        float o = sd_space_process(&sp, &p, i < 2 * SEC ? 0.9f * (float)sin(i * 0.031) : 0);
        if (fabsf(o) > peak) peak = fabsf(o);
        if (i > 29 * SEC && fabsf(o) > tail) tail = fabsf(o);
    }
    INFO("reverb max: peak %.2f, after 27 s of silence %.2g", peak, tail);
    CHECK(peak < 3 && tail < 0.05f, "stable at maximum");
    // echo density: after 80 ms, the tail is dense (few near-zero samples)
    fresh(); p.reverb_on = 1; p.rv_size = 0.6f; p.rv_pre_ms = 0; p.rv_mix = 1;
    settle(); impulse(SEC / 2);
    double env = 0; for (int i = 4000; i < 8000; i++) env += fabs(y[i]); env /= 4000;
    int sparse = 0; for (int i = 4000; i < 8000; i++) if (fabs(y[i]) < env * 0.05) sparse++;
    INFO("density 80-170 ms: %.1f %% near-silent samples", 100.0 * sparse / 4000);
    CHECK(sparse < 400, "dense tail (no audible flutter)");
}

static void t_mix_off(void) {
    // both off: exact dry; no memory: exact dry
    fresh(); settle();
    int same = 1; for (int i = 0; i < 4800; i++) { float x = 0.3f * (float)sin(i * 0.01); if (sd_space_process(&sp, &p, x) != x) same = 0; }
    CHECK(same, "off = dry, bit for bit");
    sd_space none; sd_space_init(&none, 0);
    CHECK(sd_space_process(&none, &p, 0.25f) == 0.25f, "without memory: skipped");
}

int main(void) {
    mem = malloc(sizeof(float) * sd_space_floats());
    t_delay_echoes(); t_delay_stable(); t_delay_glide(); t_spillover(); t_reverb(); t_mix_off();
    printf("space: %s\n", fails ? "FAILED" : "all passed");
    free(mem);
    return fails != 0;
}
