// Character effects per instance: drive -> fold -> crush (see SPEC.md, "Pages").
//
// Drive: algebraic soft clip f(u) = u / sqrt(1 + u^2) with first-order antiderivative
//   antialiasing (ADAA, Parker, Zavalishin & Le Bihan, DAFx 2016). F(u) = sqrt(1 + u^2), and
//   (F(u1) - F(u0)) / (u1 - u0) = (u0 + u1) / (sqrt(1 + u0^2) + sqrt(1 + u1^2)): no division by a
//   small difference, so it is exact for any step size. sqrt is correctly rounded on every
//   target (IEEE), so ARM and WebAssembly agree bit for bit.
// Fold: sine folder y = sin(pi/2 * u) with ADAA (Esqueda, Bilbao et al.: folders alias badly
//   without it). F(u) = -2/pi cos(pi/2 u) gives the closed form
//   y = sin(pi/2 * m) * sinc(pi/4 * d), m = (u0 + u1) / 2, d = u1 - u0: again no cancellation.
// Crush: quantiser (bits, continuous) and sample-and-hold (rate). Aliasing is the effect here.
// Drive and fold run at 2x the sample rate (a polyphase IIR halfband, Laurent de Soras' HIIR
//   design, tools/hiir.py: 6 coefficients, -104 dB, flat to 19.2 kHz). 4x measured 2.6x the cycles
//   on the module (filter states spill out of the FPU registers) for both instances: too much. The filters always run and the
//   dry/wet mix happens inside the oversampled domain, so partial mixes never comb-filter and
//   switching an effect on never starts a filter from cold.
// Everything is smoothed per sample (~5 ms), and on/off is a crossfade: no zipper, no clicks.
#include "engine.h"

#define PI_F 3.14159265358979f

SD_HOT static float clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

// sin(pi/2 * t) for any t: reduce to [-1, 1], odd polynomial (max error ~1e-7)
SD_HOT static float sin_q(float t) {
    // t mod 4 into [-2, 2)
    float r = t * 0.25f;
    int k = (int)r; if ((float)k > r) k--;
    t -= (float)k * 4.0f;                    // [0, 4)
    if (t >= 2.0f) t -= 4.0f;                // [-2, 2)
    if (t > 1.0f) t = 2.0f - t;              // fold into [-1, 1]
    else if (t < -1.0f) t = -2.0f - t;
    float x = t * (PI_F * 0.5f), x2 = x * x;
    // Taylor to x^13 on [-pi/2, pi/2]
    float p = -1.0f / 6227020800.0f;
    p = p * x2 + 1.0f / 39916800.0f;
    p = p * x2 - 1.0f / 362880.0f;
    p = p * x2 + 1.0f / 5040.0f;
    p = p * x2 - 1.0f / 120.0f;
    p = p * x2 + 1.0f / 6.0f;
    return x * (1.0f - x2 * p);
}

SD_HOT static float sinc(float z) {                // sin(z) / z
    float z2 = z * z;
    if (z2 < 0.25f) return 1.0f - z2 * (1.0f / 6.0f) + z2 * z2 * (1.0f / 120.0f) - z2 * z2 * z2 * (1.0f / 5040.0f);
    return sin_q(z * (2.0f / PI_F)) / z;
}

SD_HOT float sd_fx_sin_q(float t) { return sin_q(t); }

// sin(pi/2 t) from a table (4096 points per period, linear interpolation: error ~3e-7), built
// from sin_q once: the folder's sine at a few cycles instead of a polynomial with range reduction
#define SIN_N 4096
static float sin_tab[SIN_N + 1];
static int sin_ready;
SD_HOT static void sin_init(void);
SD_HOT void sd_fx_tables(void) { sin_init(); }
SD_HOT static void sin_init(void) { for (int i = 0; i <= SIN_N; i++) sin_tab[i] = sin_q((float)i * (4.0f / SIN_N)); sin_ready = 1; }
SD_HOT static float sin_t(float t) {                     // t in quarter periods, any value
    float r = t * (SIN_N / 4.0f);
    int k = (int)r; if ((float)k > r) k--;
    float fr = r - (float)k;
    k &= SIN_N - 1;
    return sin_tab[k] + (sin_tab[k + 1] - sin_tab[k]) * fr;
}

#include "hb.h"

SD_HOT void sd_fx_reset(sd_fx *f) {
    for (int k = 0; k < SD_HB1; k++) { f->u1x[k] = f->u1y[k] = f->d1x[k] = f->d1y[k] = 0; }
    for (int k = 0; k < SD_HB2; k++) { f->u2x[k] = f->u2y[k] = f->d2x[k] = f->d2y[k] = 0; }
    f->drive_u = 0; f->drive_sq = -1; f->fold_u = 0; f->tone_lp = 0; f->dc_x = 0; f->dc_y = 0;
    f->hold = 0; f->hold_ph = 1.0f;
    f->wet_drive = 0; f->wet_fold = 0; f->wet_crush = 0;
    f->g_drive = 1; f->g_fold = 1; f->sym = 0; f->step = sd_exp2f(1.0f - 8.0f); f->rate = 1; f->tone = 0.5f;
    f->lite = 0; f->n = 0; f->t_g_drive = 1; f->t_step = f->step; f->t_rate = 1; f->os = 0;
}

#define SMOOTH SD_K_SMOOTH                   // one pole, ~5 ms
#define TONE_A SD_K_TONE_A                   // one pole low pass at 800 Hz, at 2x the rate


// Smoothing as per-block linear ramps: the one-pole (~5 ms) value at the block's end, reached in
// equal steps (one exp2 per block instead of a compare per sample and value).
#define LOG2_1MS SD_K_LOG2_1MS                    // log2(1 - SMOOTH)
SD_HOT static float ramp_end(float v, float t, float k) { float e = t + (v - t) * k; float d = e - t; return (d < 1e-5f && d > -1e-5f) ? t : e; }

// One block of n samples in place. Idle (drive and fold off, crush off, nothing fading): nothing
// is computed. Filter states and parameters live in locals for the block (registers).
SD_HOT void sd_fx_block(sd_fx *f, const sd_params *p, float *buf, int n) {
    float t_wd = p->drive_on ? clampf(p->drive_mix, 0, 1) : 0;
    float t_wf = p->fold_on ? clampf(p->fold_mix, 0, 1) : 0;
    float t_wc = p->crush_on ? clampf(p->crush_mix, 0, 1) : 0;
    // drive + fold at 4x, only while one of them is on (mix > 0): the dry signal crossfades
    // into and out of the oversampled path over 5 ms, so it never clicks; when both are off the
    // filters stop (and restart from silence)
    float t_os = (t_wd > 0 || t_wf > 0) ? 1.0f : 0.0f;
    if (f->os == 0 && t_os == 0 && f->wet_crush == 0 && t_wc == 0) {     // idle
        f->wet_drive = t_wd; f->wet_fold = t_wf;
        f->hold = buf[n - 1]; f->hold_ph = 1.0f;
        return;
    }
    if (!sin_ready) sin_init();
    f->t_g_drive = sd_exp2f(clampf(p->drive, 0, 1) * 5.3f);              // gain 1..40
    f->t_step = sd_exp2f(1.0f - clampf(p->crush_bits, 1, 16));          // quantiser step
    f->t_rate = sd_exp2f(-clampf(p->crush_rate, 0, 1) * 7.0f);          // hold: 48 kHz .. 375 Hz
    float k = sd_exp2f((float)n * LOG2_1MS), inv = 1.0f / (float)n;
    #define RAMP(v, t, dv) float v = f->v, dv = (ramp_end(f->v, t, k) - f->v) * inv
    RAMP(wet_drive, t_wd, d_wd); RAMP(wet_fold, t_wf, d_wf); RAMP(wet_crush, t_wc, d_wc); RAMP(os, t_os, d_os);
    RAMP(g_drive, f->t_g_drive, d_gd); RAMP(g_fold, 1.0f + clampf(p->fold, 0, 1) * 7.0f, d_gf);
    RAMP(sym, clampf(p->fold_sym, -1, 1), d_sym); RAMP(tone, clampf(p->drive_tone, 0, 1), d_tone);
    RAMP(step, f->t_step, d_st); RAMP(rate, f->t_rate, d_rt);
    #undef RAMP
    float end_os = os + d_os * (float)n;
    int run_os = os > 0 || end_os > 0, run_crush = wet_crush > 0 || d_wc != 0;
    // the filter and shaper states, in locals for the block
    float u1x[SD_HB6], u1y[SD_HB6], d1x[SD_HB6], d1y[SD_HB6];
    for (int q = 0; q < SD_HB6; q++) { u1x[q] = f->u1x[q]; u1y[q] = f->u1y[q]; d1x[q] = f->d1x[q]; d1y[q] = f->d1y[q]; }
    float du = f->drive_u, dsq = f->drive_sq, tlp = f->tone_lp, fu = f->fold_u, dcx = f->dc_x, dcy = f->dc_y;
    float hold = f->hold, hold_ph = f->hold_ph;
    for (int i = 0; i < n; i++) {
        wet_drive += d_wd; wet_fold += d_wf; wet_crush += d_wc; os += d_os;
        g_drive += d_gd; g_fold += d_gf; sym += d_sym; tone += d_tone; step += d_st; rate += d_rt;
        float x = buf[i];
        if (run_os) {
            float norm = wet_drive > 0 ? SD_SQRTF(1.0f + g_drive * g_drive) / g_drive : 1.0f;   // 1 / f(g)
            float glo = 2.0f * (1.0f - tone), ghi = 2.0f * tone;
            if (glo > 1) glo = 1;
            if (ghi > 1) ghi = 1;
            float s4[2];
            int m = f->lite ? 1 : 2;                  // the CPU guard: shape at the base rate
            if (f->lite) s4[0] = x; else up(kHB6, SD_HB6, u1x, u1y, x, &s4[0], &s4[1]);
            for (int q = 0; q < m; q++) {
                float v = s4[q];
                if (wet_drive > 0) {                  // soft clip, ADAA: one sqrt per sample (the last one is kept)
                    float u = v * g_drive, sq = SD_SQRTF(1.0f + u * u);
                    if (dsq < 0) dsq = SD_SQRTF(1.0f + du * du);
                    float y = (du + u) / (dsq + sq) * norm;
                    du = u; dsq = sq;
                    tlp += (y - tlp) * TONE_A;        // tilt: 0 = dark, 0.5 = flat, 1 = bright
                    y = tlp * glo + (y - tlp) * ghi;
                    v = v * (1.0f - wet_drive) + y * wet_drive;      // exact at 0 and 1
                } else { du = v * g_drive; dsq = -1; tlp = v; }
                if (wet_fold > 0) {                   // sine folder, ADAA
                    float u = v * g_fold + sym;
                    float y = sin_t(0.5f * (fu + u)) * sinc((u - fu) * (PI_F * 0.25f));
                    fu = u;
                    float dc = y - dcx + SD_K_DC * dcy;   // DC blocker (~38 Hz at 2x the rate; symmetry adds DC)
                    dcx = y; dcy = dc;
                    v = v * (1.0f - wet_fold) + dc * wet_fold;
                } else { fu = v * g_fold + sym; dcx = 0; dcy = 0; }
                s4[q] = v;
            }
            float y = f->lite ? s4[0] : down(kHB6, SD_HB6, d1x, d1y, s4[0], s4[1]);
            x = x * (1.0f - os) + y * os;
        }
        if (run_crush) {                              // crush at the base rate: aliasing is the effect
            hold_ph += rate;
            if (hold_ph >= 1.0f) { hold_ph -= 1.0f; hold = x; }
            float qv = hold / step;
            int qn = (int)(qv >= 0 ? qv + 0.5f : qv - 0.5f);
            x = x * (1.0f - wet_crush) + (float)qn * step * wet_crush;
        } else { hold = x; hold_ph = 1.0f; }
        buf[i] = x;
    }
    // back into the state (exact end values, no drift from the steps)
    f->wet_drive = ramp_end(f->wet_drive, t_wd, k); f->wet_fold = ramp_end(f->wet_fold, t_wf, k);
    f->wet_crush = ramp_end(f->wet_crush, t_wc, k); f->os = ramp_end(f->os, t_os, k);
    f->g_drive = ramp_end(f->g_drive, f->t_g_drive, k); f->g_fold = ramp_end(f->g_fold, 1.0f + clampf(p->fold, 0, 1) * 7.0f, k);
    f->sym = ramp_end(f->sym, clampf(p->fold_sym, -1, 1), k); f->tone = ramp_end(f->tone, clampf(p->drive_tone, 0, 1), k);
    f->step = run_crush ? ramp_end(f->step, f->t_step, k) : f->t_step; f->rate = run_crush ? ramp_end(f->rate, f->t_rate, k) : f->t_rate;
    if (f->os == 0) {                                 // the oversampled path stopped: restart from silence
        for (int q = 0; q < SD_HB6; q++) { u1x[q] = u1y[q] = d1x[q] = d1y[q] = 0; }
    }
    for (int q = 0; q < SD_HB6; q++) { f->u1x[q] = u1x[q]; f->u1y[q] = u1y[q]; f->d1x[q] = d1x[q]; f->d1y[q] = d1y[q]; }
    f->drive_u = du; f->drive_sq = dsq; f->tone_lp = tlp; f->fold_u = fu; f->dc_x = dcx; f->dc_y = dcy;
    f->hold = hold; f->hold_ph = hold_ph;
}

SD_HOT float sd_fx_process(sd_fx *f, const sd_params *p, float x) { sd_fx_block(f, p, &x, 1); return x; }
