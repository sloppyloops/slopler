// Effect tests with measurements: aliasing (against the same curves without antialiasing),
// levels, clicks, DC, crusher steps. Spectra by Goertzel in double precision.
#define _DEFAULT_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../engine/engine.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d ", __func__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
#define INFO(...) do { printf("  "); printf(__VA_ARGS__); printf("\n"); } while (0)

#define FS 48000.0
#define N 9600                       // 0.2 s analysis window (5 Hz bins)
static float buf[N + 2000];

static double goertzel(const float *x, int n, double f) {     // amplitude of frequency f
    double w = 2 * M_PI * f / FS, c = 2 * cos(w), s1 = 0, s2 = 0;
    for (int i = 0; i < n; i++) { double s = x[i] + c * s1 - s2; s2 = s1; s1 = s; }
    double re = s1 - s2 * cos(w), im = s2 * sin(w);
    return 2 * sqrt(re * re + im * im) / n;
}

// harmonic vs alias energy of a processed sine at f0 (integer number of cycles in N)
static void spectrum(const float *y, double f0, double *harm, double *alias, double *fund) {
    *harm = *alias = 0;
    *fund = goertzel(y, N, f0);
    for (int h = 2; h <= 80; h++) {
        double f = h * f0;
        double m = fmod(f, FS); if (m > FS / 2) m = FS - m;   // where it lands
        if (m < 20 || m > FS / 2 - 20) continue;
        double a = goertzel(y, N, m);
        if (f < FS / 2) *harm += a * a; else {
            // skip aliases landing on a true harmonic bin
            int on = 0; for (int k = 1; k * f0 < FS / 2; k++) if (fabs(k * f0 - m) < 6) on = 1;
            if (!on) *alias += a * a;
        }
    }
}
static double db(double a) { return 20 * log10(a + 1e-12); }

// render a sine through the effects of instance 0, without the voice path
static void run(sd_params *p, double f0, float amp, int naive_mode) {
    sd_fx f; sd_fx_reset(&f);
    // settle the smoothed parameters first (they start from "off")
    for (int i = 0; i < 4000; i++) sd_fx_process(&f, p, 0);
    for (int i = 0; i < N + 2000; i++) {
        float x = amp * (float)sin(2 * M_PI * f0 * i / FS);
        if (naive_mode == 1) {                       // same drive curve, no antialiasing
            float g = f.g_drive, u = x * g;
            buf[i] = u / sqrtf(1 + u * u) * sqrtf(1 + g * g) / g;
        } else if (naive_mode == 2) {                // same folder, no antialiasing
            buf[i] = sd_fx_sin_q(x * f.g_fold + f.sym);
        } else buf[i] = sd_fx_process(&f, p, x);
    }
    memmove(buf, buf + 2000, N * sizeof(float));     // drop the start
}

static void t_sine(void) {
    float worst = 0;
    for (float t = -9; t < 9; t += 0.001f) { float e = fabsf(sd_fx_sin_q(t) - (float)sin(M_PI / 2 * t)); if (e > worst) worst = e; }
    CHECK(worst < 2e-6f, "sin approximation error %g", worst);
}

static void t_drive_aliasing(void) {
    sd_params p; sd_defaults(&p);
    p.drive_on = 1; p.drive = 1; p.drive_mix = 1; p.drive_tone = 0.5f;
    double f0 = 2605;                                // 521 cycles in 0.2 s
    double h, a, fu, hn, an, fun;
    run(&p, f0, 0.9f, 0); spectrum(buf, f0, &h, &a, &fu);
    run(&p, f0, 0.9f, 1); spectrum(buf, f0, &hn, &an, &fun);
    double gain = db(sqrt(a) / fu), naive = db(sqrt(an) / fun);
    INFO("drive max, 2.6 kHz: aliases %.1f dB re fundamental (no antialiasing: %.1f dB), harmonics %.1f dB", gain, naive, db(sqrt(h) / fu));
    CHECK(gain < naive - 10, "antialiasing gains at least 10 dB (%.1f vs %.1f)", gain, naive);
    CHECK(gain < -40, "aliases below -40 dB in this extreme case (%.1f)", gain);
    float peak = 0; for (int i = 0; i < N; i++) if (fabsf(buf[i]) > peak) peak = fabsf(buf[i]);
    CHECK(peak <= 1.0001f, "full scale stays full scale: peak %g", peak);
    // a realistic setting: drive 60 %, the same tone
    p.drive = 0.6f; run(&p, f0, 0.9f, 0); spectrum(buf, f0, &h, &a, &fu);
    INFO("drive 60 %%, 2.6 kHz: aliases %.1f dB", db(sqrt(a) / fu));
    CHECK(db(sqrt(a) / fu) < -60, "realistic drive: aliases below -60 dB");
    p.drive = 1;

}

static void t_fold_aliasing(void) {
    sd_params p; sd_defaults(&p);
    p.fold_on = 1; p.fold = 1; p.fold_mix = 1; p.fold_sym = 0;
    double f0 = 5005, h, a, fu, hn, an, fun;
    run(&p, f0, 0.9f, 0); spectrum(buf, f0, &h, &a, &fu);
    run(&p, f0, 0.9f, 2); spectrum(buf, f0, &hn, &an, &fun);
    double gain = db(sqrt(a) / (fu + 1e-9)), naive = db(sqrt(an) / (fun + 1e-9));
    INFO("fold max, 5 kHz: aliases %.1f dB re fundamental (no antialiasing: %.1f dB)", gain, naive);
    CHECK(gain < naive - 10, "antialiasing gains at least 10 dB (%.1f vs %.1f)", gain, naive);
    // DC with symmetry
    p.fold_sym = 0.7f; p.fold = 0.6f;
    run(&p, 1305, 0.9f, 0);
    double mean = 0; for (int i = 0; i < N; i++) mean += buf[i]; mean /= N;
    CHECK(fabs(mean) < 0.01, "DC blocked with symmetry: mean %g", mean);
}

static void t_crush(void) {
    sd_params p; sd_defaults(&p);
    p.crush_on = 1; p.crush_bits = 3; p.crush_rate = 0; p.crush_mix = 1;
    run(&p, 440, 0.9f, 0);
    float levels[64]; int n = 0;
    for (int i = 0; i < N; i++) { int seen = 0; for (int k = 0; k < n; k++) if (levels[k] == buf[i]) seen = 1; if (!seen && n < 64) levels[n++] = buf[i]; }
    CHECK(n <= 9, "3 bits: at most 9 levels, got %d", n);
    p.crush_bits = 16; p.crush_rate = 1;            // 48k / 128 = 375 Hz hold
    run(&p, 440, 0.9f, 0);
    int changes = 0; for (int i = 1; i < N; i++) if (buf[i] != buf[i - 1]) changes++;
    CHECK(changes > 60 && changes < 90, "rate 100 %%: holds ~375 times a second (%d in 0.2 s)", changes);
}

static void t_clickless(void) {
    // switching drive on and off while a sine plays: no step bigger than the fully driven signal's own
    sd_params p; sd_defaults(&p);
    p.drive = 1; p.drive_mix = 1;
    sd_fx f; sd_fx_reset(&f);
    float prev = 0, steady = 0, trans = 0;
    for (int i = 0; i < 14400; i++) {
        if (i == 2400) p.drive_on = 1;
        if (i == 9600) p.drive_on = 0;
        float x = 0.5f * (float)sin(2 * M_PI * 200 * i / FS), y = sd_fx_process(&f, &p, x);
        float st = fabsf(y - prev); prev = y;
        if (i >= 6000 && i < 9600) { if (st > steady) steady = st; }
        else if (i > 10) { if (st > trans) trans = st; }
    }
    INFO("on/off: largest step %.4f, driven steady state %.4f", trans, steady);
    CHECK(trans <= steady * 1.05f, "on/off without clicks");
}

static void t_off_and_mix(void) {
    // all off: the oversampling filters are transparent (level and distortion)
    sd_params p; sd_defaults(&p);
    run(&p, 1000, 0.5f, 0);
    double fu, h, a; spectrum(buf, 1000, &h, &a, &fu);
    INFO("all off, 1 kHz: level %+.4f dB, harmonics %.1f dB", db(fu / 0.5), db(sqrt(h) / fu));
    CHECK(fabs(db(fu / 0.5)) < 0.001 && db(sqrt(h) / fu) < -100, "transparent when off");
    run(&p, 20000, 0.5f, 0); fu = goertzel(buf, N, 20000);
    CHECK(fabs(db(fu / 0.5)) < 0.01, "flat to 20 kHz: %+.4f dB", db(fu / 0.5));
    // mix 0 with the effect on = off, bit for bit
    sd_params q = p; q.drive_on = 1; q.drive = 1; q.drive_mix = 0; q.fold_on = 1; q.fold_mix = 0;
    sd_fx f1, f2; sd_fx_reset(&f1); sd_fx_reset(&f2);
    int same = 1;
    for (int i = 0; i < 4800; i++) { float x = 0.3f * (float)sin(i * 0.05); if (sd_fx_process(&f1, &p, x) != sd_fx_process(&f2, &q, x)) same = 0; }
    CHECK(same, "mix 0 = off, bit for bit");
}

static void t_engine_path(void) {
    // through the engine: drive on, an instance plays louder (saturated) but never clips past full scale
    static int16_t d[48000], out[2 * 4800];
    for (int i = 0; i < 48000; i++) d[i] = (int16_t)(20000 * sin(i * 0.05));
    sd_sample s = {d, 48000, 48000};
    sd_engine e; sd_init(&e); sd_set_sample(&e, 0, &s);
    e.in[0].p.level = 1; e.in[0].p.drive_on = 1; e.in[0].p.drive = 1;
    sd_trigger(&e, 0); sd_render(&e, out, 4800);
    int peak = 0; for (int i = 2400; i < 4800; i++) if (abs(out[2 * i]) > peak) peak = abs(out[2 * i]);
    CHECK(peak > 25000 && peak <= 32768, "driven instance: peak %d", peak);
    CHECK(out[2 * 4000 + 1] == 0, "instance 2 untouched");
}

int main(void) {
    t_sine(); t_drive_aliasing(); t_fold_aliasing(); t_crush(); t_clickless(); t_off_and_mix(); t_engine_path();
    printf("fx: %s\n", fails ? "FAILED" : "all passed");
    return fails != 0;
}
