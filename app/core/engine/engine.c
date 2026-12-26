// Sample Drum engine (see engine.h).
#include "engine.h"

// 2^x without libm: integer part by exponent bits, fraction by a 6th-order polynomial
// (max relative error ~2e-7 over [0,1)); the same operations everywhere.
SD_HOT float sd_exp2f(float x) {
    if (x > 30.f) x = 30.f;
    if (x < -30.f) x = -30.f;
    int i = (int)x;
    if ((float)i > x) i--;                     // floor
    float f = x - (float)i;
    float p = 1.5403530393381606e-4f;
    p = p * f + 1.3333558146428443e-3f;
    p = p * f + 9.6181291076284772e-3f;
    p = p * f + 5.5504108664821580e-2f;
    p = p * f + 2.4022650695910071e-1f;
    p = p * f + 6.9314718055994531e-1f;
    p = p * f + 1.0f;
    union { float f; uint32_t u; } s;
    s.u = (uint32_t)(i + 127) << 23;
    return p * s.f;
}

SD_HOT static float clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
SD_HOT static int clampi(int x, int lo, int hi) { return x < lo ? lo : x > hi ? hi : x; }

SD_HOT void sd_defaults(sd_params *p) {
#if SD_SEND_BUS
    p->pan = 0; p->send_dly = 0; p->send_rv = 0;
#endif
    p->pitch = 0; p->fine = 0;
    p->start = 0; p->end = 1;
    p->slices = 0; p->slice = 0;
    p->level = 0.8f;
    p->loop = SD_LOOP_OFF; p->reverse = 0; p->choke = 0; p->voices = 1;   // retrigger by default
    p->order = SD_ORDER_SEL; p->rpt = 1; p->len_div = 2; p->chance = 1; p->vary = 0; p->gate_len = 1;
    p->attack = 0; p->hold = 0; p->decay = 0;
    p->acurve = 0; p->dcurve = 0;
    p->drive_on = 0; p->drive = 0.5f; p->drive_tone = 0.5f; p->drive_mix = 1;
    p->fold_on = 0; p->fold = 0.3f; p->fold_sym = 0; p->fold_mix = 1;
    p->crush_on = 0; p->crush_bits = 8; p->crush_rate = 0.5f; p->crush_mix = 1;
    p->delay_on = 0; p->delay_ms = 250; p->delay_fb = 0.4f; p->delay_tone = 0.5f; p->delay_mix = 0.3f;
    p->reverb_on = 0; p->rv_size = 0.6f; p->rv_damp = 0.5f; p->rv_pre_ms = 10; p->rv_mix = 0.25f;
    p->cv2_target = 0; p->cv2_amount = 1;
    p->seq_len = SD_SEQ_STEPS;
    for (int i = 0; i < SD_SEQ_STEPS; i++) p->seq[i] = i;
}

SD_HOT static void reset_play(sd_instance *in) {
    for (int v = 0; v < SD_VOICES; v++) in->v[v].active = 0;
    in->whole = 0; in->sustain = 0; in->roll_on = 0; in->cur_slice = -1; in->last_main_slice = -1;
}

// a parameters copy, a word at a time: no memcpy (the compiler's copy of a struct calls it, and RAM code may not
// call into the flash: SD_HOT); sd_params is 4-byte fields only
SD_HOT static void pcopy(sd_params *d, const sd_params *s) {
    uint32_t *dd = (uint32_t *)(void *)d;
    const uint32_t *ss = (const uint32_t *)(const void *)s;
    for (uint32_t n = sizeof(sd_params) / 4u; n; n--) *dd++ = *ss++;
}

SD_HOT void sd_init(sd_engine *e) {
    e->lite = 0;
    sd_fx_tables();                                 // (built here, not on first use: two cores may render at once)
#if SD_SEND_BUS
    sd_space_init(&e->bus, 0);
    sd_defaults(&e->bus_p);
    e->bus_p.delay_on = 1; e->bus_p.reverb_on = 1;  // the sends open: a part's send is what it sends
    e->bus_dg = e->bus_rg = 1.0f;
    e->master = 1.0f;
#endif
    for (int k = 0; k < SD_INSTANCES; k++) {
        sd_instance *in = &e->in[k];
        sd_defaults(&in->p);
        pcopy(&in->eff, &in->p);
        for (int s = 0; s < SD_MAX_SLICES; s++) in->nlock[s] = 0;
        in->s = 0;
        in->vel = 1.0f; in->key_pitch = 0.0f; in->tag = in->roll_tag = 0;
        reset_play(in);
        in->slice_cv = -1; in->cv2 = -1; in->cv_pitch = 0;
        in->peak = 0;
        e->hits[k] = 0; e->hit_slice[k] = -1; e->last_order[k] = -1;
        in->now = 0; in->last_hit = 0; in->gap = 0; in->have_gap = 0;
        in->step = -1;
        in->rng = 0x9E3779B9u ^ (uint32_t)(k * 0x85EBCA6Bu);
        sd_fx_reset(&in->fx);
        sd_space_init(&in->sp, 0);
    }
}

SD_HOT int sd_attach_memory(sd_engine *e, float *mem, uint32_t floats) {
    uint32_t need = sd_space_floats();
#if SD_SEND_BUS
    if (floats < need) return 0;                    // one delay and one reverb, the bus's
    sd_space_init(&e->bus, mem);
    return 1;
#endif
    if (floats < need * SD_INSTANCES) return 0;
    for (int k = 0; k < SD_INSTANCES; k++) sd_space_init(&e->in[k].sp, mem + need * (uint32_t)k);
    return 1;
}

SD_HOT int sd_attach_memory2(sd_engine *e, float *slow, uint32_t slow_floats, float *fast, uint32_t fast_floats) {
    uint32_t nf = sd_space_fast_floats(), ns = sd_space_floats() - nf;
    if (slow_floats < ns * SD_INSTANCES || fast_floats < nf * SD_INSTANCES) return 0;
    for (int k = 0; k < SD_INSTANCES; k++) sd_space_init2(&e->in[k].sp, slow + ns * (uint32_t)k, fast + nf * (uint32_t)k);
    return 1;
}

SD_HOT void sd_set_sample(sd_engine *e, int inst, const sd_sample *s) {
    sd_instance *in = &e->in[inst];
    reset_play(in);
    in->s = s;
}

// ---- parameters from outside (presets, USB): every field into its range, NaN to the default ---
SD_HOT static float fix(float v, float lo, float hi, float def) { return v == v ? (v < lo ? lo : v > hi ? hi : v) : def; }
SD_HOT static int fixi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
SD_HOT void sd_sanitize(sd_params *p) {
    sd_params d; sd_defaults(&d);
#if SD_SEND_BUS
    p->pan = fix(p->pan, -1, 1, 0); p->send_dly = fix(p->send_dly, 0, 1, 0); p->send_rv = fix(p->send_rv, 0, 1, 0);
#endif
#if SD_MARKS
    p->marked = p->marked ? 1 : 0;
    p->mark[0] = 0;
    for (int k = 1; k < SD_MAX_SLICES; k++) {               // rising, inside 0..1 (a damaged preset too)
        float m = fix(p->mark[k], 0, 1, 0);
        p->mark[k] = m < p->mark[k - 1] ? p->mark[k - 1] : m;
    }
#endif
    p->pitch = fix(p->pitch, -48, 48, 0); p->fine = fix(p->fine, -100, 100, 0);
    p->start = fix(p->start, 0, 1, 0); p->end = fix(p->end, 0, 1, 1);
    if (p->end < p->start + 0.001f) { p->start = 0; p->end = 1; }       // always a real region
    p->slices = fixi(p->slices, 0, SD_MAX_SLICES); if (p->slices == 1) p->slices = 0;
    p->slice = fixi(p->slice, 0, p->slices ? p->slices : 0);
    p->level = fix(p->level, 0, 1, d.level);
    p->loop = fixi(p->loop, 0, 2); p->reverse = !!p->reverse; p->choke = !!p->choke; p->voices = fixi(p->voices, 1, 2);
    p->rpt = fixi(p->rpt, 1, SD_RPT_INF); p->len_div = fixi(p->len_div, 0, 6);
    p->chance = fix(p->chance, 0, 1, 1); p->vary = fix(p->vary, -1, 1, 0); p->gate_len = fix(p->gate_len, 0.1f, 1, 1);
    p->attack = fix(p->attack, 0, 2, 0); p->hold = fix(p->hold, 0, 2, 0); p->decay = fix(p->decay, 0, 8, 0);
    p->acurve = fix(p->acurve, -1, 1, 0); p->dcurve = fix(p->dcurve, -1, 1, 0);
    p->drive_on = !!p->drive_on; p->drive = fix(p->drive, 0, 1, d.drive); p->drive_tone = fix(p->drive_tone, 0, 1, d.drive_tone); p->drive_mix = fix(p->drive_mix, 0, 1, 1);
    p->fold_on = !!p->fold_on; p->fold = fix(p->fold, 0, 1, d.fold); p->fold_sym = fix(p->fold_sym, -1, 1, 0); p->fold_mix = fix(p->fold_mix, 0, 1, 1);
    p->crush_on = !!p->crush_on; p->crush_bits = fix(p->crush_bits, 1, 16, d.crush_bits); p->crush_rate = fix(p->crush_rate, 0, 1, d.crush_rate); p->crush_mix = fix(p->crush_mix, 0, 1, 1);
    p->delay_on = !!p->delay_on; p->delay_ms = fix(p->delay_ms, 1, 2000, d.delay_ms); p->delay_fb = fix(p->delay_fb, 0, 0.95f, d.delay_fb);
    p->delay_tone = fix(p->delay_tone, 0, 1, d.delay_tone); p->delay_mix = fix(p->delay_mix, 0, 1, d.delay_mix);
    p->reverb_on = !!p->reverb_on; p->rv_size = fix(p->rv_size, 0, 1, d.rv_size); p->rv_damp = fix(p->rv_damp, 0, 1, d.rv_damp);
    p->rv_pre_ms = fix(p->rv_pre_ms, 0, 200, d.rv_pre_ms); p->rv_mix = fix(p->rv_mix, 0, 1, d.rv_mix);
    p->cv2_target = fixi(p->cv2_target, 0, SD_CV2_COUNT - 1); p->cv2_amount = fix(p->cv2_amount, -1, 1, 1);
    p->order = fixi(p->order, 0, SD_ORDER_SEQ);
    p->seq_len = fixi(p->seq_len, 1, SD_SEQ_STEPS);
    for (int i = 0; i < SD_SEQ_STEPS; i++) p->seq[i] = fixi(p->seq[i], SD_SEQ_REST, SD_SEQ_ALL);
}

// ---- slice locks ---------------------------------------------------------------------------
SD_HOT void sd_lock_set(sd_instance *in, int slice, uint16_t off, const void *value) {
    if (slice < 0 || slice >= SD_MAX_SLICES || (unsigned)off + 4u > sizeof(sd_params)) return;
    uint32_t bits; const uint8_t *src = value; uint8_t *d = (uint8_t *)&bits;
    for (int i = 0; i < 4; i++) d[i] = src[i];
    for (int i = 0; i < in->nlock[slice]; i++) if (in->lock[slice][i].off == off) { in->lock[slice][i].bits = bits; return; }
    if (in->nlock[slice] >= SD_LOCKS) return;
    in->lock[slice][in->nlock[slice]].off = off;
    in->lock[slice][in->nlock[slice]++].bits = bits;
}
SD_HOT int sd_lock_get(const sd_instance *in, int slice, uint16_t off, void *value) {
    if (slice < 0 || slice >= SD_MAX_SLICES) return 0;
    for (int i = 0; i < in->nlock[slice]; i++) if (in->lock[slice][i].off == off) {
        if (value) { const uint8_t *src = (const uint8_t *)&in->lock[slice][i].bits; uint8_t *d = value; for (int b = 0; b < 4; b++) d[b] = src[b]; }
        return 1;
    }
    return 0;
}
SD_HOT void sd_lock_clear(sd_instance *in, int slice, uint16_t off) {
    if (slice < 0 || slice >= SD_MAX_SLICES) return;
    for (int i = 0; i < in->nlock[slice]; i++) if (in->lock[slice][i].off == off) {
        in->lock[slice][i] = in->lock[slice][--in->nlock[slice]];
        return;
    }
}
SD_HOT void sd_effective(const sd_instance *in, int slice, sd_params *out) {
    pcopy(out, &in->p);
    if (slice < 0 || slice >= SD_MAX_SLICES) return;
    for (int i = 0; i < in->nlock[slice] && i < SD_LOCKS; i++) {
        if ((unsigned)in->lock[slice][i].off + 4u > sizeof(sd_params) || (in->lock[slice][i].off & 3)) continue;   // never outside
        const uint8_t *src = (const uint8_t *)&in->lock[slice][i].bits;
        uint8_t *d = (uint8_t *)out + in->lock[slice][i].off;
        for (int b = 0; b < 4; b++) d[b] = src[b];
    }
}

// ---- CV 2: modulation on top of the knob / lock values (the panel shows the set values) ------
// cv2 0..1 (0..5 V). PITCH: 1 V = 12 semitones x amount (1 V/oct at 100 %); START / END: +amount
// of the sample per 5 V; LEVEL: a VCA (amount > 0: 0 V silent .. 5 V full); DECAY: +4 s x amount;
// CHANCE / VARY: +amount; RPT: + up to 16 x amount.
SD_HOT static void cv2_mod(const sd_instance *in, sd_params *q) {
    float c = in->cv2;
    if (c < 0 || q->cv2_target == SD_CV2_NONE) return;
    float a = clampf(q->cv2_amount, -1, 1);
    switch (q->cv2_target) {
        case SD_CV2_PITCH: q->pitch += c * 60.0f * a; break;
        case SD_CV2_START: q->start = clampf(q->start + c * a, 0, q->end - 0.001f); break;
        case SD_CV2_END: q->end = clampf(q->end + c * a, q->start + 0.001f, 1); break;
        case SD_CV2_LEVEL: { float g = a >= 0 ? 1.0f - a + a * c : 1.0f + a * c; q->level *= clampf(g, 0, 1); break; }
        case SD_CV2_DECAY: q->decay = clampf(q->decay + c * 4.0f * a, 0, 8); break;
        case SD_CV2_CHANCE: q->chance = clampf(q->chance + c * a, 0, 1); break;
        case SD_CV2_VARY: q->vary = clampf(q->vary + c * a, -1, 1); break;
        case SD_CV2_RPT: q->rpt = clampi(q->rpt + (int)(c * 16.0f * a), 1, SD_RPT_INF - 1); break;
    }
}
SD_HOT static void eff_mod(const sd_instance *in, int slice, sd_params *out) { sd_effective(in, slice, out); cv2_mod(in, out); }
SD_HOT static void region(const sd_instance *in, int k, float *lo, float *hi) { sd_params q; pcopy(&q, &in->p); cv2_mod(in, &q); sd_slice_region(&q, k, lo, hi); }

// uint64 division and remainder without the compiler's runtime (__udivdi3 / __umoddi3: the FM-1's toolchain has
// none): exact; a loop's wrap and a slice's end are the only callers, and their numbers are mostly small
SD_HOT static uint64_t udivmod64(uint64_t n, uint64_t d, uint64_t *rem) {
    if (!d) { *rem = 0; return 0; }
    if (n < d) { *rem = n; return 0; }
    if (!(n >> 32)) { uint32_t q = (uint32_t)n / (uint32_t)d; *rem = (uint32_t)n - q * (uint32_t)d; return q; }
    uint64_t q = 0, r = 0;
    for (int i = 63; i >= 0; i--) {
        r = r << 1 | (n >> i & 1u);
        if (r >= d) { r -= d; q |= (uint64_t)1 << i; }
    }
    *rem = r;
    return q;
}
SD_HOT static inline uint64_t udiv64(uint64_t n, uint64_t d) { uint64_t r; return udivmod64(n, d, &r); }
SD_HOT static inline uint64_t umod64(uint64_t n, uint64_t d) {
    if (n < d) return n;
    if (n - d < d) return n - d;                  // a wrap past the end by less than the loop: the usual case
    uint64_t r; udivmod64(n, d, &r); return r;
}

// a float to uint64 without the compiler's runtime (__fixunssfdi: the FM-1's toolchain has none): the part above
// 2^32 and the rest, each converted through uint32 (both exact: a float has 24 bits, and its value minus a multiple
// of 2^32 within it is representable), so the result is the direct conversion's, bit for bit
SD_HOT static inline uint64_t f2u64(float x) {
    if (!(x > 0.0f)) return 0;
    if (x < 4294967296.0f) return (uint64_t)(uint32_t)x;
    if (x >= 18446744073709551616.0f) return ~(uint64_t)0;
    uint32_t hi = (uint32_t)(x * (1.0f / 4294967296.0f));
    float rem = x - (float)hi * 4294967296.0f;
    return ((uint64_t)hi << 32) + (uint64_t)(uint32_t)(rem > 0.0f ? rem : 0.0f);
}

// ---- slices --------------------------------------------------------------------------------
SD_HOT int sd_nslices(const sd_params *p) { return p->slices >= 2 ? p->slices : 1; }

SD_HOT int sd_current_slice(const sd_instance *in) {
    int n = in->p.slices;
    if (n < 2) return 0;
    if (in->slice_cv >= 0) {
        if (in->slice_cv >= SD_CV_WHOLE) return n;            // top zone: ALL
        int k = (int)(clampf(in->slice_cv, 0, 1) * (1.0f / SD_CV_WHOLE) * (float)n);
        return k >= n ? n - 1 : k;
    }
    return clampi(in->p.slice, 0, n);
}

#if SD_MARKS
SD_HOT static float mark_at(const sd_params *p, int k) {           // slice k's start, 0..1 of start..end
    return k <= 0 ? 0.0f : k >= p->slices ? 1.0f : p->mark[k];
}
#endif
SD_HOT void sd_slice_region(const sd_params *p, int k, float *lo, float *hi) {
    float a = clampf(p->start, 0, 1), b = clampf(p->end, 0, 1);
    if (b < a) { float t = a; a = b; b = t; }
#if SD_MARKS
    if (p->marked && p->slices >= 2 && k >= 0 && k < p->slices) {
        *lo = a + (b - a) * mark_at(p, k);
        *hi = k == p->slices - 1 ? b : a + (b - a) * mark_at(p, k + 1);
        return;
    }
#endif
    if (p->slices >= 2 && k >= 0 && k < p->slices) {
        float w = (b - a) / (float)p->slices;
        *lo = a + w * (float)k;
        *hi = k == p->slices - 1 ? b : a + w * (float)(k + 1);
    } else {
        *lo = a; *hi = b;
    }
}

SD_HOT static uint32_t rnd(sd_instance *in) { uint32_t x = in->rng; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return in->rng = x; }
SD_HOT static float rnd01(sd_instance *in) { return (float)(rnd(in) >> 8) * (1.0f / 16777216.0f); }

SD_HOT static float ratio_of(const sd_instance *in, const sd_params *vp, float extra) {
    float r = sd_exp2f((vp->pitch + vp->fine * 0.01f + extra + in->cv_pitch) * (1.0f / 12.0f));
    if (in->s && in->s->rate && in->s->rate != SD_RATE) r *= (float)in->s->rate * (1.0f / SD_RATE);
    return r;
}
// a slice's playing time in output frames
SD_HOT static uint32_t slice_frames(const sd_instance *in, int k, const sd_params *vp) {
    float lo, hi;
    region(in, k, &lo, &hi);
    float f = (hi - lo) * (float)in->s->len / ratio_of(in, vp, 0);
    return f < 1 ? 1 : (uint32_t)f;
}

SD_HOT static sd_voice *voice_alloc(sd_instance *in) {
    sd_voice *best = 0;
    for (int v = 0; v < SD_VOICES; v++) if (!in->v[v].active) return &in->v[v];
    for (int v = 0; v < SD_VOICES; v++)                     // a fading one, closest to silence
        if (in->v[v].fade_out && in->v[v].role != SD_ROLE_MAIN && (!best || in->v[v].fade_out < best->fade_out)) best = &in->v[v];
    if (best) return best;
    for (int v = 0; v < SD_VOICES; v++)                     // else the oldest that is not the WHOLE playhead
        if (in->v[v].role != SD_ROLE_MAIN && (!best || in->v[v].age > best->age)) best = &in->v[v];
    return best ? best : &in->v[0];
}

SD_HOT static void fade_voices(sd_instance *in, int keep_main) {
    for (int v = 0; v < SD_VOICES; v++) {
        sd_voice *vo = &in->v[v];
        if (vo->active && !vo->fade_out && !(keep_main && vo->role == SD_ROLE_MAIN)) vo->fade_out = SD_FADE;
    }
}

// start a voice on slice k (or the whole start..end for the WHOLE playhead)
SD_HOT static void start_voice(sd_instance *in, int k, int role, float pitch_off, float gain, uint32_t gate) {
    sd_params vp;
    eff_mod(in, role == SD_ROLE_MAIN ? -1 : k, &vp);
    sd_voice *vo = voice_alloc(in);
    float lo, hi;
    region(in, role == SD_ROLE_MAIN ? -1 : k, &lo, &hi);
    uint64_t len = (uint64_t)in->s->len;
    uint64_t L = f2u64(lo * (float)len), H = f2u64(hi * (float)len);
    if (H > len) H = len;
    if (H <= L + 1) H = L + 2 <= len ? L + 2 : len;
    vo->lo = L << 32;
    vo->hi = H << 32;
    vo->dir = vp.reverse ? -1 : 1;
    vo->pos = vp.reverse ? ((H - 1) << 32) : (L << 32);
    vo->age = 0;
    vo->fade_out = 0;
    vo->role = role;
    vo->slice = role == SD_ROLE_MAIN ? -1 : k;
    vo->pitch_off = pitch_off + in->key_pitch;
    vo->tag = in->tag;
    vo->gain = gain * in->vel;
    vo->duck = vo->duck_to = 1;
    vo->gate_left = gate;
    vo->active = 1;
}

static const float kDiv[7] = {1.0f / 2, 1.0f / 3, 1.0f / 4, 1.0f / 6, 1.0f / 8, 1.0f / 12, 1.0f / 16};

// does slice k's rule fire now? (consumes the random generator only when it could)
SD_HOT static int rule_fires(sd_instance *in, const sd_params *vp) {
    if (vp->rpt <= 1) return 0;
    return rnd01(in) < clampf(vp->chance, 0, 1);
}

SD_HOT static void start_roll(sd_instance *in, int k, const sd_params *vp, uint32_t unit, int whole) {
    in->roll_tag = in->tag;
    uint32_t len = (uint32_t)((float)unit * kDiv[clampi(vp->len_div, 0, 6)] + 0.5f);
    if (len < 4 * SD_FADE) len = 4 * SD_FADE;
    in->roll_on = 1; in->roll_slice = k; in->roll_i = 0;
    in->roll_n = vp->rpt >= SD_RPT_INF ? 0 : clampi(vp->rpt, 1, 16);   // 0 = until the next hit
    in->roll_len = len; in->roll_next = 0; in->roll_whole = whole;
}

SD_HOT static void fire_repeat(sd_instance *in) {
    sd_params vp;
    eff_mod(in, in->roll_slice, &vp);
    int inf = in->roll_n == 0, i = in->roll_i;
    float frac = inf ? (i >= 15 ? 1.0f : (float)i / 15.0f) : (in->roll_n > 1 ? (float)i / (float)(in->roll_n - 1) : 0.0f);
    float vary = clampf(vp.vary, -1, 1);
    float pitch_off = 12.0f * vary * frac, gain = vary < 0 ? 1.0f + vary * frac : 1.0f;
    int last = !inf && i == in->roll_n - 1;
    uint32_t gate = (uint32_t)(clampf(vp.gate_len, 0.1f, 1) * (float)in->roll_len);
    if (gate < 2 * SD_FADE) gate = 2 * SD_FADE;
    if (last && !in->roll_whole && vp.gate_len >= 1.0f) gate = 0;   // the last repeat of a hit rings out
    fade_voices(in, 1);
    if (in->roll_whole) for (int v = 0; v < SD_VOICES; v++) if (in->v[v].active && in->v[v].role == SD_ROLE_MAIN) in->v[v].duck_to = 0;
    start_voice(in, in->roll_slice, SD_ROLE_REPEAT, pitch_off, gain, gate);
    in->roll_i++;
    in->roll_next = in->roll_len;
}

SD_HOT static void hit_k(sd_engine *e, int inst, int sustain, int force) {
    sd_instance *in = &e->in[inst];
    if (!in->s || !in->s->len) return;
    // the time between hits sets the repeat length (a sequencer's tempo, no clock cable)
    uint32_t t = in->now + 1, g = t - in->last_hit;            // last_hit holds now + 1 (0 = no hit yet)
    in->have_gap = in->last_hit != 0 && g >= SD_GAP_MIN && g <= 4 * SD_RATE;
    if (in->have_gap) in->gap = g;
    in->last_hit = t;
    in->roll_on = 0;
    in->whole = 0;
    int n = sd_nslices(&in->p), k;
    // ALL (browse or CV zone) wins over FWD / REV / RND; the pattern (SEQ) has its own ALL steps
    int all = in->p.order != SD_ORDER_SEQ && in->p.slices >= 2 && sd_current_slice(in) >= in->p.slices;
    if (force >= 0) k = in->p.slices >= 2 ? clampi(force, 0, in->p.slices) : 0;   // a key: this slice
    else if (all) k = n;
    else switch (in->p.order) {
        case SD_ORDER_FWD: k = in->step = in->step < 0 ? 0 : (in->step + 1) % n; break;
        case SD_ORDER_REV: k = in->step = in->step <= 0 ? n - 1 : in->step - 1; break;
        case SD_ORDER_RND: k = in->step = (int)(rnd(in) % (uint32_t)n); break;
        case SD_ORDER_SEQ: {
            int len = in->p.seq_len < 1 ? 1 : in->p.seq_len > SD_SEQ_STEPS ? SD_SEQ_STEPS : in->p.seq_len;
            in->step = in->step < 0 || e->last_order[inst] != SD_ORDER_SEQ ? 0 : (in->step + 1) % len;
            e->last_order[inst] = SD_ORDER_SEQ;
            int st = in->p.seq[in->step];
            // a rest, or a slice the sample is not cut into (the grid shows no pad for it): nothing
            // new plays, the last hit rings on
            if (st == SD_SEQ_REST || (st < SD_SEQ_ALL && st >= n)) return;
            k = st >= SD_SEQ_ALL ? (in->p.slices >= 2 ? in->p.slices : 0) : st;
            break;
        }
        default: k = sd_current_slice(in);
    }
    if (force < 0) e->last_order[inst] = in->p.order;
    e->hits[inst]++;
    e->hit_slice[inst] = in->p.slices >= 2 && k >= in->p.slices ? SD_SEQ_ALL : k;
    // retrigger (voices 1, or choke): every sounding voice fades out over 2 ms while the new hit
    // starts in another slot, so the cut never clicks. Overlap (voices 2): hits ring on.
    if (in->p.choke || in->p.voices <= 1) fade_voices(in, 0);
    else for (int v = 0; v < SD_VOICES; v++) if (in->v[v].active && in->v[v].role == SD_ROLE_MAIN) in->v[v].fade_out = SD_FADE;
    if (in->p.slices >= 2 && k >= in->p.slices) {            // ALL: the whole wave, slices as time slots
        in->whole = 1; in->sustain = sustain; in->gate_t0 = in->now; in->roll_tag = in->tag;
        in->last_main_slice = -1;
        start_voice(in, -1, SD_ROLE_MAIN, 0, 1, 0);
        return;
    }
    in->cur_slice = k;
    sd_params vp;
    eff_mod(in, k, &vp);
    if (rule_fires(in, &vp)) start_roll(in, k, &vp, in->have_gap ? in->gap : slice_frames(in, k, &vp), 0);
    else start_voice(in, k, SD_ROLE_HIT, 0, 1, 0);
}

SD_HOT static void hit(sd_engine *e, int inst, int sustain) {
    e->in[inst].vel = 1.0f; e->in[inst].key_pitch = 0.0f; e->in[inst].tag = 0;
    hit_k(e, inst, sustain, -1);
}
SD_HOT void sd_trigger(sd_engine *e, int inst) { hit(e, inst, 0); }
SD_HOT void sd_trigger_slice(sd_engine *e, int inst, int k, int sustain, float vel, float semitones) {
    if (inst < 0 || inst >= SD_INSTANCES) return;
    e->in[inst].vel = vel != vel ? 1.0f : vel < 0 ? 0.0f : vel > 1 ? 1.0f : vel;
    e->in[inst].key_pitch = semitones != semitones ? 0.0f : semitones < -48 ? -48.0f : semitones > 48 ? 48.0f : semitones;
    hit_k(e, inst, sustain, k < 0 ? 0 : k);
}
SD_HOT void sd_release(sd_engine *e, int inst) { sd_gate(e, inst, 0); }
SD_HOT void sd_set_tag(sd_engine *e, int inst, int tag) { if (inst >= 0 && inst < SD_INSTANCES) e->in[inst].tag = tag; }
SD_HOT void sd_release_tag(sd_engine *e, int inst, int tag) {
    if (inst < 0 || inst >= SD_INSTANCES || !tag) return;
    sd_instance *in = &e->in[inst];
    for (int v = 0; v < SD_VOICES; v++)
        if (in->v[v].active && in->v[v].tag == tag && !in->v[v].fade_out) in->v[v].fade_out = SD_FADE;
    if (in->roll_on && in->roll_tag == tag) in->roll_on = 0;
    if (in->whole && in->roll_tag == tag) { in->whole = 0; in->sustain = 0; }
}
SD_HOT void sd_seq_reset(sd_engine *e, int inst) { e->in[SD_INST(inst)].step = -1; }

SD_HOT void sd_gate(sd_engine *e, int inst, int on) {
    sd_instance *in = &e->in[SD_INST(inst)];
    if (on) { hit(e, SD_INST(inst), 1); return; }
    if (in->whole && in->sustain && in->now - in->gate_t0 > SD_RATE / 20) {   // held: release stops it
        fade_voices(in, 0);
        in->roll_on = 0; in->whole = 0;
    }
    in->sustain = 0;
}

// envelope shape: c in -1..1; 0 = linear, >0 = slow start (convex), <0 = fast start
SD_HOT static float curve(float x, float c) {
    if (c >= 0) return x * (1 - c) + x * x * x * c;
    float y = 1 - x;
    return x * (1 + c) + (1 - y * y * y) * -c;
}

SD_HOT static float envelope(const sd_params *p, uint32_t age) {
    float t = (float)age * (1.0f / SD_RATE);
    float a = p->attack, h = p->hold, d = p->decay;
    if (a > 0 && t < a) return curve(t / a, p->acurve);
    t -= a;
    if (d <= 0) return 1;                         // decay 0: sustain to the end of the slice
    if (t < h) return 1;
    t -= h;
    if (t >= d) return 0;
    return 1 - curve(t / d, p->dcurve);
}

SD_HOT static int16_t sat16(float x) {
    if (x > 32767.f) return 32767;
    if (x < -32768.f) return -32768;
    return (int16_t)(x >= 0 ? x + 0.5f : x - 0.5f);
}

// START / END (and slices) may move while a voice plays: the voice follows its region. Past the new
// end (start, playing backwards) it wraps when looping, otherwise it fades out (2 ms, no click).
SD_HOT static void follow_region(const sd_instance *in, sd_voice *vo, const sd_params *q) {
    float lo, hi;
    region(in, vo->role == SD_ROLE_MAIN ? -1 : vo->slice, &lo, &hi);
    uint64_t len = (uint64_t)in->s->len;
    uint64_t L = f2u64(lo * (float)len), H = f2u64(hi * (float)len);
    if (H > len) H = len;
    if (H <= L + 1) H = L + 2 <= len ? L + 2 : len;
    vo->lo = L << 32; vo->hi = H << 32;
    int out = vo->pos >= vo->hi || vo->pos < vo->lo;            // outside start..end, either way
    if (!out) return;
    if (q->loop != SD_LOOP_OFF && vo->hi > vo->lo) {
        uint64_t span = vo->hi - vo->lo;
        if (vo->pos >= vo->hi) vo->pos = vo->lo + umod64(vo->pos - vo->hi, span);
        else vo->pos = vo->hi - 1 - umod64(vo->lo - vo->pos, span);
    } else if (!vo->fade_out) vo->fade_out = SD_FADE;
}

// one voice over n frames, mixed into acc (the per-sample work: interpolation, envelope, fades)
SD_HOT static void render_voice(const sd_sample *s, sd_voice *vo, const sd_params *q, float ratio, uint64_t step, float *acc, int n) {
    const int16_t *d = s->data;
    uint32_t len = s->len;
    // the envelope at the chunk's ends, linear in between (no divisions per sample)
    float e0 = envelope(q, vo->age), de = (envelope(q, vo->age + (uint32_t)n) - e0) * (1.0f / (float)n);
    float inv_ratio = 1.0f / ratio;
    uint32_t end_age = q->decay > 0 ? (uint32_t)((q->attack + q->hold + q->decay) * SD_RATE) + 1 : 0xFFFFFFFFu;
    for (int f = 0; f < n; f++, e0 += de) {
        uint32_t i = (uint32_t)(vo->pos >> 32);
        if (i >= len) { vo->active = 0; return; }         // (a fade past a moved end can run off the sample)
        float fr = (float)(uint32_t)(vo->pos & 0xFFFFFFFFu) * (1.0f / 4294967296.0f);
        float x;
#if SD_IMA
        if (s->fmt == SD_FMT_IMA4) {
            int16_t a, b;
            sd_ima_pair(s->ima, s->ckpt, len, &vo->ic, i, &a, &b);
            x = (float)a + ((float)b - (float)a) * fr;
        } else
#endif
        {
            uint32_t j = i + 1 < len ? i + 1 : i;
            x = (float)d[i] + ((float)d[j] - (float)d[i]) * fr;
        }
        // edge fades: from the hit, and before the region's end (one-shot only)
        float g = e0;
        if (vo->age < SD_FADE) g *= (float)vo->age * (1.0f / SD_FADE);
        if (q->loop == SD_LOOP_OFF) {
            uint64_t left = vo->dir > 0 ? (vo->hi - vo->pos) : (vo->pos - vo->lo);
            float rem = (float)(uint32_t)(left >> 32) * inv_ratio;
            if (rem < (float)SD_FADE) g *= rem * (1.0f / SD_FADE);
        }
        if (vo->gate_left && !--vo->gate_left && !vo->fade_out) vo->fade_out = SD_FADE;   // gated repeat
        if (vo->duck != vo->duck_to) {                                                     // 2 ms duck ramp
            float dd = vo->duck_to - vo->duck, st = 1.0f / SD_FADE;
            vo->duck = dd > st ? vo->duck + st : dd < -st ? vo->duck - st : vo->duck_to;
        }
        g *= vo->gain * vo->duck;
        if (vo->fade_out) { g *= (float)vo->fade_out * (1.0f / SD_FADE); if (!--vo->fade_out) vo->active = 0; }
        vo->env = g;
        acc[f] += x * g;
        // advance; ends and loops
        vo->age++;
        if (vo->dir > 0) {
            vo->pos += step;
            if (vo->pos >= vo->hi) {
                if (vo->fade_out) {}                    // fading out past a moved end: let the fade finish
                else if (q->loop == SD_LOOP_FWD) vo->pos = vo->lo + umod64(vo->pos - vo->hi, vo->hi - vo->lo);
                else if (q->loop == SD_LOOP_PINGPONG) {
                    // reflect off the end; on a region shorter than one step, stay inside it
                    uint64_t o = umod64(vo->pos - vo->hi, vo->hi - vo->lo), top = vo->hi - (1ull << 32);
                    vo->pos = top >= vo->lo + o ? top - o : vo->lo;
                    vo->dir = -1;
                }
                else vo->active = 0;
            }
        } else {
            if (vo->pos < vo->lo + step) {
                uint64_t over = vo->lo + step - vo->pos;
                if (vo->fade_out) { if (vo->pos >= step) vo->pos -= step; else vo->active = 0; }
                else if (q->loop == SD_LOOP_FWD) vo->pos = vo->hi - umod64(over, vo->hi - vo->lo);
                else if (q->loop == SD_LOOP_PINGPONG) {
                    vo->pos = vo->lo + umod64(over, vo->hi - vo->lo);
                    if (vo->pos >= vo->hi) vo->pos = vo->lo;
                    vo->dir = 1;
                }
                else vo->active = 0;
            } else vo->pos -= step;
        }
        if (vo->age > end_age) vo->active = 0;   // envelope finished
        if (!vo->active) return;
    }
}

// WHOLE: the slice a sample index lies in, and how many frames until the playhead leaves it
SD_HOT static int slice_of(const sd_instance *in, uint32_t i, float lo, float hi) {
    float pos = (float)i / (float)in->s->len;
#if SD_MARKS
    if (in->p.marked) {
        float r = (pos - lo) / (hi - lo);
        int k = 0;
        while (k < in->p.slices - 1 && r >= mark_at(&in->p, k + 1)) k++;
        return k;
    }
#endif
    int ks = (int)((pos - lo) / (hi - lo) * (float)in->p.slices);
    return clampi(ks, 0, in->p.slices - 1);
}
SD_HOT static int frames_to_next_slice(const sd_instance *in, const sd_voice *m, uint64_t step, float lo, float hi, int limit) {
    if (!step) return limit;
    uint32_t i = (uint32_t)(m->pos >> 32);
    int ks = slice_of(in, i, lo, hi);
    // the first index (in the playing direction) in another slice: from the float estimate, then exact
    float w = (hi - lo) / (float)in->p.slices;
    uint32_t len = in->s->len, b;
#if SD_MARKS
    #define EDGE(k) (in->p.marked ? lo + (hi - lo) * mark_at(&in->p, (k)) : lo + w * (float)(k))
#else
    #define EDGE(k) (lo + w * (float)(k))
#endif
    if (m->dir > 0) {
        float e = EDGE(ks + 1) * (float)len;
        b = e < 0 ? 0 : e >= (float)len ? len : (uint32_t)e;
        while (b > i + 1 && slice_of(in, b - 1, lo, hi) != ks) b--;
        while (b < len && slice_of(in, b, lo, hi) == ks) b++;
        if (b >= (uint32_t)(m->hi >> 32)) b = (uint32_t)(m->hi >> 32);          // the region's end (or a loop's wrap)
        uint64_t target = (uint64_t)b << 32;
        if (target <= m->pos) return 1;
        uint64_t fr = udiv64(target - m->pos + step - 1, step);
        return fr < (uint64_t)limit ? (int)fr : limit;
    } else {
        float e = EDGE(ks) * (float)len;
        b = e <= 0 ? 0 : (uint32_t)e;
        while (b < i && slice_of(in, b, lo, hi) != ks) b++;
        while (b > 0 && slice_of(in, b - 1, lo, hi) == ks) b--;
        uint64_t target = (uint64_t)b << 32;                                   // leave when pos < target
        if (m->pos < target) return 1;
        uint64_t fr = udiv64(m->pos - target, step) + 1;
        return fr < (uint64_t)limit ? (int)fr : limit;
    }
    #undef EDGE
}

#define CHUNK 32
#if SD_SEND_BUS
static void bus_out(sd_engine *e, int16_t *out, int frames);
#endif
// one instance over frames: into out's channel k (its own jack), or with the send bus into the mix mx
SD_HOT static void render_inst(sd_engine *e, int k, int16_t *out, int frames, sd_mix *mx) {
#if !SD_SEND_BUS
    (void)mx;
#else
    (void)out;
#endif
        sd_instance *in = &e->in[k];
        const sd_sample *s = in->s;
        int f = 0;
#if SD_SEND_BUS
        {                                        // a part with nothing sounding and no effect tail: only its clock moves
            int busy = in->roll_on || in->whole || in->fx.os > 0 || in->fx.wet_crush > 0 || in->fx.wet_drive > 0 || in->fx.wet_fold > 0;
            for (int v = 0; v < SD_VOICES && !busy; v++) busy = in->v[v].active;
            if (!busy) { in->now += (uint32_t)frames; in->peak *= 0.9f; return; }
        }
#endif
        while (f < frames) {
            // ---- events at this frame ----
            sd_voice *m = 0;
            float wlo = 0, whi = 1;
            if (in->whole) {                         // WHOLE: the playhead entering a slice applies its rule
                for (int v = 0; v < SD_VOICES; v++) if (in->v[v].active && in->v[v].role == SD_ROLE_MAIN && !in->v[v].fade_out) m = &in->v[v];
                if (!m) in->whole = 0;
                else if (in->p.slices >= 2 && s) {
                    region(in, -1, &wlo, &whi);
                    int ks = slice_of(in, (uint32_t)(m->pos >> 32), wlo, whi);
                    if (ks != in->last_main_slice) {
                        in->last_main_slice = ks;
                        in->cur_slice = ks;
                        sd_params rp;
                        eff_mod(in, ks, &rp);
                        if (!in->roll_on && rule_fires(in, &rp)) start_roll(in, ks, &rp, slice_frames(in, ks, &rp), 1);
                    }
                }
            }
            if (in->roll_on && in->roll_next == 0) {
                if (in->roll_n && in->roll_i >= in->roll_n) {            // done
                    in->roll_on = 0;
                    for (int v = 0; v < SD_VOICES; v++) if (in->v[v].role == SD_ROLE_MAIN) in->v[v].duck_to = 1;
                } else {
                    fire_repeat(in);
                    if (!in->roll_whole && in->roll_n && in->roll_i >= in->roll_n) in->roll_on = 0;   // a hit's last repeat
                }
            }
            // ---- this chunk's values ----
            eff_mod(in, in->cur_slice, &in->eff);
            sd_params vp[SD_VOICES];
            float ratio[SD_VOICES];
            uint64_t step[SD_VOICES];
            for (int v = 0; v < SD_VOICES; v++) {
                sd_voice *vo = &in->v[v];
                if (!vo->active) continue;
                eff_mod(in, vo->role == SD_ROLE_MAIN ? -1 : vo->slice, &vp[v]);
                if (s) follow_region(in, vo, &vp[v]);
                ratio[v] = ratio_of(in, &vp[v], vo->pitch_off);
                step[v] = f2u64(ratio[v] * 4294967296.0f);
            }
            int n = frames - f < CHUNK ? frames - f : CHUNK;
            if (in->roll_on && (int)in->roll_next < n) n = (int)in->roll_next;
            if (m && in->whole && in->p.slices >= 2 && s) {
                int v = (int)(m - in->v);
                n = frames_to_next_slice(in, m, step[v], wlo, whi, n);
            }
            // ---- render ----
            float buf[CHUNK];
            for (int i = 0; i < n; i++) buf[i] = 0;
            if (s) for (int v = 0; v < SD_VOICES; v++) if (in->v[v].active) render_voice(s, &in->v[v], &vp[v], ratio[v], step[v], buf, n);
            for (int i = 0; i < n; i++) buf[i] *= 1.0f / 32768.f;            // full scale = 1 for the effects
            if (in->fx.lite != e->lite) {               // the guard switched: restart the filters cleanly
                in->fx.lite = e->lite;
                for (int q = 0; q < SD_HB1; q++) { in->fx.u1x[q] = in->fx.u1y[q] = in->fx.d1x[q] = in->fx.d1y[q] = 0; }
            }
            sd_fx_block(&in->fx, &in->eff, buf, n);
            sd_space_block(&in->sp, &in->eff, buf, n);
#if SD_SEND_BUS
            {                                           // into the mix and the sends
                float level = clampf(in->eff.level, 0, 1), pan = clampf(in->eff.pan, -1, 1);
                float gl = level * (pan > 0 ? 1.0f - pan : 1.0f), gr = level * (pan < 0 ? 1.0f + pan : 1.0f);
                float gd = level * clampf(in->eff.send_dly, 0, 1), gv = level * clampf(in->eff.send_rv, 0, 1);
                for (int i = 0; i < n; i++) {
                    float x = buf[i];
                    mx->l[f + i] += x * gl; mx->r[f + i] += x * gr;
                    mx->d[f + i] += x * gd; mx->v[f + i] += x * gv;
                    float a = (x < 0 ? -x : x) * level * 32768.f;
                    in->peak = a > in->peak ? a : in->peak * 0.9999f;
                }
            }
#else
            float level = clampf(in->eff.level, 0, 1) * 32768.f;
            for (int i = 0; i < n; i++) {
                int16_t o = sat16(buf[i] * level);
                out[2 * (f + i) + k] = o;
                float a = o < 0 ? -(float)o : (float)o;
                in->peak = a > in->peak ? a : in->peak * 0.9999f;
            }
#endif
            in->now += (uint32_t)n;
            if (in->roll_on) in->roll_next -= (uint32_t)n;
            f += n;
        }
    }

SD_HOT void sd_render(sd_engine *e, int16_t *out, int frames) {
#if SD_SEND_BUS
    while (frames > SD_BUS_FRAMES) { sd_render(e, out, SD_BUS_FRAMES); out += 2 * SD_BUS_FRAMES; frames -= SD_BUS_FRAMES; }
    sd_mix_clear(&e->mix, frames);
    sd_render_parts(e, 0, SD_INSTANCES, frames, &e->mix);
    sd_bus_mix(e, out, frames, 0);
#else
    for (int k = 0; k < SD_INSTANCES; k++) render_inst(e, k, out, frames, 0);
#endif
}
#if SD_SEND_BUS
SD_HOT void sd_mix_clear(sd_mix *m, int frames) {
    for (int i = 0; i < frames; i++) m->l[i] = m->r[i] = m->d[i] = m->v[i] = 0;
}
// parts first .. first + count - 1 into m (frames <= SD_BUS_FRAMES): a core's share
SD_HOT void sd_render_parts(sd_engine *e, int first, int count, int frames, sd_mix *m) {
    if (frames > SD_BUS_FRAMES) frames = SD_BUS_FRAMES;
    for (int k = first; k < first + count && k < SD_INSTANCES; k++) render_inst(e, k, 0, frames, m);
}
// the engine's own mix (and another core's, when given), through the shared delay and reverb, to out
SD_HOT void sd_bus_mix(sd_engine *e, int16_t *out, int frames, const sd_mix *other) {
    if (other) for (int i = 0; i < frames; i++) {
        e->mix.l[i] += other->l[i]; e->mix.r[i] += other->r[i]; e->mix.d[i] += other->d[i]; e->mix.v[i] += other->v[i];
    }
    bus_out(e, out, frames);
}
#endif

#if SD_SEND_BUS
// the shared delay and reverb on the sends, then the mix to the stereo out. Each of them runs fully wet on its own
// send (the dry is the mix's); a send switched off ramps to 0 over a block and lets the tail ring on.
SD_HOT static void bus_out(sd_engine *e, int16_t *out, int frames) {
    sd_params bp;
    pcopy(&bp, &e->bus_p);
    float dg = e->bus_dg, rg = e->bus_rg;
    float td = e->bus_p.delay_on ? 1.0f : 0.0f, tr = e->bus_p.reverb_on ? 1.0f : 0.0f;
    float ddg = (td - dg) / (float)frames, drg = (tr - rg) / (float)frames, in_d = 0, in_r = 0;
    bp.delay_on = 1; bp.delay_mix = 1.0f; bp.reverb_on = 1; bp.rv_mix = 1.0f;
    for (int i = 0; i < frames; i++) {
        dg += ddg; rg += drg; e->mix.d[i] *= dg; e->mix.v[i] *= rg;
        in_d += e->mix.d[i] < 0 ? -e->mix.d[i] : e->mix.d[i];
        in_r += e->mix.v[i] < 0 ? -e->mix.v[i] : e->mix.v[i];
    }
    e->bus_dg = td; e->bus_rg = tr;
    // each sleeps once nothing goes in and what comes out has died away (-100 dB): the delay for its whole line,
    // the reverb for 2 s, as an instance's own do
    if (in_d > 0 || e->bus_dq < (uint32_t)SD_DELAY_MAX + SD_RATE / 10) {
        float o = 0;
        sd_space_delay(&e->bus, &bp, e->mix.d, frames);
        for (int i = 0; i < frames; i++) o += e->mix.d[i] < 0 ? -e->mix.d[i] : e->mix.d[i];
        e->bus_dq = in_d == 0 && o < 1e-5f * (float)frames ? e->bus_dq + (uint32_t)frames : 0;
    }
    for (int i = 0; i < frames; i++) e->mix.v[i] += 0.25f * e->mix.d[i];   // the echoes into the reverb a little
    in_r = 0;
    for (int i = 0; i < frames; i++) in_r += e->mix.v[i] < 0 ? -e->mix.v[i] : e->mix.v[i];
    if (in_r > 0 || e->bus_rq < 2u * SD_RATE) {
        float o = 0;
        sd_space_reverb(&e->bus, &bp, e->mix.v, frames);
        for (int i = 0; i < frames; i++) o += e->mix.v[i] < 0 ? -e->mix.v[i] : e->mix.v[i];
        e->bus_rq = in_r == 0 && o < 1e-6f * (float)frames ? e->bus_rq + (uint32_t)frames : 0;
    }
    float g = clampf(e->master, 0, 1) * 32768.f;
    for (int i = 0; i < frames; i++) {
        float w = e->mix.d[i] + e->mix.v[i];
        out[2 * i] = sat16((e->mix.l[i] + w) * g);
        out[2 * i + 1] = sat16((e->mix.r[i] + w) * g);
    }
}
#endif
