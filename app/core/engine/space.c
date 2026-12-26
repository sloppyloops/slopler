// Space effects per instance: delay -> reverb (after drive / fold / crush, before level).
//
// Delay: up to 2 s. Time changes glide (one pole, ~100 ms) like tape, read with 4-point Hermite
//   interpolation, so turning TIME never clicks or zippers. In the feedback loop: tone (one-pole
//   low pass 500 Hz .. 20 kHz), 60 Hz high pass, gentle soft clip: 95 % feedback cannot run away.
// Reverb: Dattorro plate ("Effect Design Part 1", J. Audio Eng. Soc. 1997): pre-delay, input
//   bandwidth filter, four input diffusers, a figure-eight tank of two modulated allpasses,
//   damping and decay, seven output taps. Mono in, the left taps out (each instance has its own
//   jack). The tank runs at 24 kHz (Dattorro designed it for 29.76 kHz; lengths scaled to 24 kHz),
//   between halfband decimation and interpolation: half the work and half the memory, so its
//   lines fit in the module's internal SRAM (measured: SDRAM made the reverb cost 1700 cycles a
//   sample). The dry signal stays at the full rate.
// ON switches the input send only: turning an effect off lets its tail ring out (spillover).
// MIX: dry stays full up to 50 %, wet reaches full at 50 % (dry fades out above it).
// Memory comes from the platform (SDRAM on the module): sd_attach_memory(). Without it the
// space effects are skipped.
#include "engine.h"

#include "hb.h"
#define SC(n) ((int)((n) * (SD_RATE / 2) / 29761.0 + 0.5))   // Dattorro's lengths at half rate
#ifndef SD_DELAY_MAX
#define SD_DELAY_MAX 131072                                // 2.73 s at 48 kHz (the platform may give less)
#endif
#define DELAY_MAX SD_DELAY_MAX
#define PRE_MAX (200 * (SD_RATE / 2000) + 4)               // pre-delay at half rate
#define EXC 6                                              // tank modulation, samples (24 kHz)
enum { AP_IN1, AP_IN2, AP_IN3, AP_IN4, AP_L1, D_L1, AP_L2, D_L2, AP_R1, D_R1, AP_R2, D_R2, PRE, N_LINES };
static const int kLen[N_LINES] = {
    SC(142), SC(107), SC(379), SC(277),
    SC(672) + EXC + 2, SC(4453), SC(1800), SC(3720),
    SC(908) + EXC + 2, SC(4217), SC(2656), SC(3163),
    PRE_MAX,
};

SD_HOT static float clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
SD_HOT static float flush(float x) { return (x < 1e-15f && x > -1e-15f) ? 0.0f : x; }   // no denormals in tails

SD_HOT uint32_t sd_space_fast_floats(void) {                   // the tank and diffusers (fast memory)
    uint32_t n = 0;
    for (int k = 0; k < N_LINES; k++) n += (uint32_t)kLen[k] + 1;
    return n;
}
SD_HOT uint32_t sd_space_floats(void) { return DELAY_MAX + sd_space_fast_floats(); }

SD_HOT static void line(sd_line *l, float **mem, int n) { l->b = *mem; l->n = n; l->p = 0; *mem += n; for (int i = 0; i < n; i++) l->b[i] = 0; }
SD_HOT static void put(sd_line *l, float x) { l->b[l->p] = x; if (++l->p == l->n) l->p = 0; }
SD_HOT static float tap(const sd_line *l, int d) { int i = l->p - d; if (i < 0) i += l->n; return l->b[i]; }   // d = 1..n
SD_HOT void sd_space_init2(sd_space *s, float *mem, float *fast) {
    s->ready = mem != 0;
    s->d_send = 0; s->d_wet = 0; s->d_time = s->d_time1 = 250 * (SD_RATE / 1000); s->d_lp = 0; s->d_hp = 0; s->d_tone = 0.5f; s->d_fb = 0;
    s->r_send = 0; s->r_wet = 0; s->r_decay = 0.5f; s->r_damp = 0.5f; s->r_pre = SD_PRE_INIT;
    s->r_bw = 0; s->r_lpl = 0; s->r_lpr = 0; s->lfo = 0;
    s->n = 0; s->d_quiet = s->r_quiet = 0xFFFFFFFFu; s->d_a = 0.5f; s->t_decay = 0.5f;
    for (int k = 0; k < SD_HB1; k++) { s->dnx[k] = s->dny[k] = s->upx[k] = s->upy[k] = 0; }
    s->phase = 0; s->xa = 0; s->w1 = 0;
    s->o1s = 0; s->o1c = 1; s->o2s = 1; s->o2c = 0;
    s->d_dry = 1; s->r_dry = 1;
    if (!mem) return;
    line(&s->delay, &mem, DELAY_MAX);
    if (!fast) fast = mem;
    // the reverb's lines: one ring with a shared write pointer (as Mutable Instruments' FxEngine);
    // line k is the segment base[k] .. base[k] + len (delays 0 .. len)
    s->rv = fast; s->rv_n = (int)sd_space_fast_floats(); s->rv_p = 0;
    for (int k = 0, b = 0; k < N_LINES; k++) { s->rv_base[k] = b; b += kLen[k] + 1; }
    for (int i = 0; i < s->rv_n; i++) s->rv[i] = 0;
}
SD_HOT void sd_space_init(sd_space *s, float *mem) { sd_space_init2(s, mem, 0); }

#define SMOOTH SD_K_SMOOTH                    // ~5 ms
#define GLIDE SD_K_GLIDE                      // ~100 ms: delay time
#define LOG2_1MS SD_K_LOG2_1MS                // log2(1 - SMOOTH)
#define LOG2_1MG SD_K_LOG2_1MG                // log2(1 - GLIDE)
SD_HOT static float ramp_end(float v, float t, float k) { float e = t + (v - t) * k; float d = e - t; return (d < 1e-6f && d > -1e-6f) ? t : e; }
SD_HOT static float dry_gain(float mix) { float g = 2.0f * (1.0f - mix); return g > 1 ? 1 : g; }
SD_HOT static float wet_gain(float mix) { float g = 2.0f * mix; return g > 1 ? 1 : g; }

SD_HOT static float hermite(const sd_line *l, float d) {
    int i = (int)d; float t = d - (float)i;
    float xm1 = tap(l, i - 1 < 1 ? 1 : i - 1), x0 = tap(l, i), x1 = tap(l, i + 1), x2 = tap(l, i + 2);
    float c1 = 0.5f * (x1 - xm1), c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2, c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
    return ((c3 * t + c2) * t + c1) * t + x0;
}

// One block of n samples in place. Targets (exp2) once per block, smoothing per sample. Each of
// delay and reverb sleeps as a whole once it is off and its tail has died away.
SD_HOT void sd_space_delay(sd_space *s, const sd_params *p, float *buf, int n) {
    if (!s->ready) return;
    // ---- delay: awake while on, fading, or its tail is still above -100 dB within a buffer ----
    if (p->delay_on || s->d_send > 0 || s->d_quiet < DELAY_MAX + SD_RATE / 10) {
        float dmix = clampf(p->delay_mix, 0, 1);
        float t_send = p->delay_on ? 1.0f : 0.0f, t_dry = p->delay_on ? dry_gain(dmix) : 1.0f, t_wet = wet_gain(dmix);
        float t_time = (float)(int)(clampf(p->delay_ms, 1, 2000) * SD_RATE_MS + 0.5f),   // whole samples
              t_fb = clampf(p->delay_fb, 0, 0.95f), t_tone = clampf(p->delay_tone, 0, 1);
        s->d_a = 1.0f - sd_exp2f(-2.0f * 3.14159265f * 500.0f * sd_exp2f(s->d_tone * 5.32f) / (float)SD_RATE * 1.44269504f);
        float k = sd_exp2f((float)n * LOG2_1MS), inv = 1.0f / (float)n;
        float send = s->d_send, dsend = (ramp_end(send, t_send, k) - send) * inv;
        float dry = s->d_dry, ddry = (ramp_end(dry, t_dry, k) - dry) * inv;
        float wet = s->d_wet, dwet = (ramp_end(wet, t_wet, k) - wet) * inv;
        float fb = s->d_fb, dfb = (ramp_end(fb, t_fb, k) - fb) * inv;
        float t1 = s->d_time1, tm = s->d_time, lp = s->d_lp, hp = s->d_hp, a = s->d_a, loud = 0;
        int settled = t1 == tm && tm == t_time && t_time == (float)(int)t_time;
        for (int i = 0; i < n; i++) {
            float x = buf[i];
            send += dsend; dry += ddry; wet += dwet; fb += dfb;
            t1 += (t_time - t1) * GLIDE;                  // two stages: the speed ramps,
            tm += (t1 - tm) * GLIDE;                      // so a jump never kinks the wave
            float rd = tm < 2.0f ? 2.0f : tm;
            // settled on a whole number of samples: read it directly; gliding: Hermite
            float echo = settled ? tap(&s->delay, (int)rd) : hermite(&s->delay, rd);
            // loop filters: tone low pass (500 Hz .. 20 kHz), 60 Hz high pass, soft clip
            lp += (echo - lp) * a;
            hp += (lp - hp) * SD_K_HP60;                  // 1 - exp(-2 pi 60 / rate)
            float f = lp - hp;
            f = f / SD_SQRTF(1.0f + 0.25f * f * f);
            float w = flush(x * send + f * fb);
            put(&s->delay, w);
            loud += (w < 0 ? -w : w) + (echo < 0 ? -echo : echo);
            buf[i] = x * dry + echo * wet;
        }
        s->d_send = ramp_end(s->d_send, t_send, k); s->d_dry = ramp_end(s->d_dry, t_dry, k);
        s->d_wet = ramp_end(s->d_wet, t_wet, k); s->d_fb = ramp_end(s->d_fb, t_fb, k);
        s->d_tone = ramp_end(s->d_tone, t_tone, k);
        { float d1 = t_time - t1, d2 = t_time - tm; if (d1 < 0.01f && d1 > -0.01f && d2 < 0.01f && d2 > -0.01f) t1 = tm = t_time; }
        s->d_time1 = t1; s->d_time = tm; s->d_lp = lp; s->d_hp = hp;
        s->d_quiet = loud < 1e-5f * (float)n ? s->d_quiet + (uint32_t)n : 0;
    }
}

// the reverb alone (sd_space_block runs the delay, then this)
SD_HOT void sd_space_reverb(sd_space *s, const sd_params *p, float *buf, int n) {
    if (!s->ready) return;
    // ---- reverb: awake while on, fading, or the tank has not been silent (-120 dB) for 2 s ----
    if (!(p->reverb_on || s->r_send > 0 || s->r_quiet < 2 * SD_RATE)) return;
    float rmix = clampf(p->rv_mix, 0, 1);
    float t_send = p->reverb_on ? 1.0f : 0.0f, t_dry = p->reverb_on ? dry_gain(rmix) : 1.0f, t_wet = wet_gain(rmix);
    // SIZE: RT60 0.6 s .. 16 s on an exponential scale; tank decay = exp(-1.2 / RT60) (fitted to
    // measured impulse responses, tests/space_test.c)
    float rt = 0.6f * sd_exp2f(clampf(p->rv_size, 0, 1) * 4.74f);
    s->t_decay = sd_exp2f(-1.2f / rt * 1.44269504f);
    float t_damp = clampf(p->rv_damp, 0, 1) * 0.9f, t_pre = clampf(p->rv_pre_ms, 0, 200) * SD_RATE2_MS;
    // parameters as linear ramps over the block (the one-pole value at its end)
    float k48 = sd_exp2f((float)n * LOG2_1MS), k24 = sd_exp2f((float)n * LOG2_1MS), kg = sd_exp2f((float)n * 0.5f * LOG2_1MG);
    float inv = 1.0f / (float)n, inv24 = 2.0f / (float)n;
    float send = s->r_send, dsend = (ramp_end(s->r_send, t_send, k48) - send) * inv;
    float dry = s->r_dry, ddry = (ramp_end(s->r_dry, t_dry, k48) - dry) * inv;
    float wetg = s->r_wet, dwet = (ramp_end(s->r_wet, t_wet, k48) - wetg) * inv;
    float dec = s->r_decay, ddec = (ramp_end(s->r_decay, s->t_decay, k24) - dec) * inv24;
    float dmp = s->r_damp, ddmp = (ramp_end(s->r_damp, t_damp, k24) - dmp) * inv24;
    float pre = s->r_pre, dpre = (ramp_end(s->r_pre, t_pre, kg) - pre) * inv24;
    float *rv = s->rv;
    int N = s->rv_n, ptr = s->rv_p;
    const int *base = s->rv_base;
    int at[N_LINES];                                  // each line's write index this step
    #define RD(k, d) ({ int ix_ = at[k] + (d); rv[ix_ >= N ? ix_ - N : ix_]; })
    #define WR(k, v) rv[at[k]] = (v)
    #define AP(k, x, g) ({ float d_ = RD(k, kLen[k]), w_ = (x) + (g) * d_; WR(k, flush(w_)); d_ - (g) * w_; })
    float dnx[SD_HB6], dny[SD_HB6], upx[SD_HB6], upy[SD_HB6];
    for (int q = 0; q < SD_HB6; q++) { dnx[q] = s->dnx[q]; dny[q] = s->dny[q]; upx[q] = s->upx[q]; upy[q] = s->upy[q]; }
    float xa = s->xa, w1 = s->w1;
    int phase = s->phase;
    float bw = s->r_bw, lpl = s->r_lpl, lpr = s->r_lpr, o1s = s->o1s, o1c = s->o1c, o2s = s->o2s, o2c = s->o2c;
    float quiet = 0;
    for (int i = 0; i < n; i++) {
        float x = buf[i];
        send += dsend; dry += ddry; wetg += dwet;
        float wet;
        if (!phase) { xa = x * send; wet = w1; phase = 1; }        // first of a pair: the held output
        else {
            phase = 0;
            // one tank step at 24 kHz
            dec += ddec; dmp += ddmp; pre += dpre;
            if (--ptr < 0) ptr += N;
            for (int q = 0; q < N_LINES; q++) { int ix = ptr + base[q]; at[q] = ix >= N ? ix - N : ix; }
            float v = down(kHB6, SD_HB6, dnx, dny, xa, x * send);
            WR(PRE, flush(v));
            float pd = pre < 1.0f ? 1.0f : pre;
            int ip = (int)pd;
            float in = RD(PRE, ip) + (RD(PRE, ip + 1) - RD(PRE, ip)) * (pd - (float)ip);
            bw += (in - bw) * 0.9995f;
            in = bw;
            in = AP(AP_IN1, in, 0.75f);
            in = AP(AP_IN2, in, 0.75f);
            in = AP(AP_IN3, in, 0.625f);
            in = AP(AP_IN4, in, 0.625f);
            // tank modulation: two slow sine LFOs (~0.5 and ~0.31 Hz) as rotating oscillators
            o1s += SD_K_LFO1 * o1c; o1c -= SD_K_LFO1 * o1s;
            o2s += SD_K_LFO2 * o2c; o2c -= SD_K_LFO2 * o2s;
            float dd2 = clampf(dec + 0.15f, 0.25f, 0.5f);
            float l_in = in + dec * RD(D_R2, kLen[D_R2]);
            float r_in = in + dec * RD(D_L2, kLen[D_L2]);
            // modulated allpasses: the delay is L - EXC - 1 +/- EXC, read with linear interpolation
            float ml = (float)(kLen[AP_L1] - EXC - 1) + o1s * (float)EXC, mr = (float)(kLen[AP_R1] - EXC - 1) + o2s * (float)EXC;
            int il = (int)ml, ir = (int)mr;
            float dl = RD(AP_L1, il) + (RD(AP_L1, il + 1) - RD(AP_L1, il)) * (ml - (float)il);
            float wl = l_in + 0.70f * dl; WR(AP_L1, flush(wl));
            float l = dl - 0.70f * wl;
            WR(D_L1, flush(l));
            l = RD(D_L1, kLen[D_L1]);
            lpl = flush(l * (1.0f - dmp) + lpl * dmp);
            l = AP(AP_L2, lpl * dec, dd2);
            WR(D_L2, l);
            float dr = RD(AP_R1, ir) + (RD(AP_R1, ir + 1) - RD(AP_R1, ir)) * (mr - (float)ir);
            float wr = r_in + 0.70f * dr; WR(AP_R1, flush(wr));
            float r = dr - 0.70f * wr;
            WR(D_R1, flush(r));
            r = RD(D_R1, kLen[D_R1]);
            lpr = flush(r * (1.0f - dmp) + lpr * dmp);
            r = AP(AP_R2, lpr * dec, dd2);
            WR(D_R2, r);
            // left output taps (Dattorro table 2), scaled; written this step, so tap d = delay d - 1
            float w24 = RD(D_R1, SC(266) - 1) + RD(D_R1, SC(2974) - 1) - RD(AP_R2, SC(1913) - 1)
                      + RD(D_R2, SC(1996) - 1) - RD(D_L1, SC(1990) - 1) - RD(AP_L2, SC(187) - 1)
                      - RD(D_L2, SC(1066) - 1);
            quiet += (w24 < 0 ? -w24 : w24) + (l < 0 ? -l : l) + (r < 0 ? -r : r) + (in < 0 ? -in : in);
            float w0;
            up(kHB6, SD_HB6, upx, upy, flush(w24), &w0, &w1);
            wet = w0;
        }
        buf[i] = x * dry + 0.6f * wet * wetg;
    }
    for (int q = 0; q < SD_HB6; q++) { s->dnx[q] = dnx[q]; s->dny[q] = dny[q]; s->upx[q] = upx[q]; s->upy[q] = upy[q]; }
    s->xa = xa; s->w1 = w1; s->phase = phase;
    #undef RD
    #undef WR
    #undef AP
    s->rv_p = ptr;
    s->r_bw = bw; s->r_lpl = lpl; s->r_lpr = lpr; s->o1s = o1s; s->o1c = o1c; s->o2s = o2s; s->o2c = o2c;
    s->r_send = ramp_end(s->r_send, t_send, k48); s->r_dry = ramp_end(s->r_dry, t_dry, k48); s->r_wet = ramp_end(s->r_wet, t_wet, k48);
    s->r_decay = ramp_end(s->r_decay, s->t_decay, k24); s->r_damp = ramp_end(s->r_damp, t_damp, k24); s->r_pre = ramp_end(s->r_pre, t_pre, kg);
    s->r_quiet = quiet < 1e-6f * (float)n ? s->r_quiet + (uint32_t)n : 0;   // silent (-120 dB) for 2 s: it sleeps
}

// delay then reverb, in place (an instance's own, as Sample Drum has them)
SD_HOT void sd_space_block(sd_space *s, const sd_params *p, float *buf, int n) {
    sd_space_delay(s, p, buf, n);
    sd_space_reverb(s, p, buf, n);
}

SD_HOT float sd_space_process(sd_space *s, const sd_params *p, float x) { sd_space_block(s, p, &x, 1); return x; }
