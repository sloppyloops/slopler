/* SPDX-License-Identifier: MPL-2.0 */
/* MELODY: SLOPLER's own two voices over the four parts, always in key: TUNE (brass, saws) and an 808. The ARP button is
 * their page; ARP again changes hands between the two. The white keys are the steps of the scale, so there is no wrong
 * note. REC writes what is played into the running sequencer; PRESET makes a new idea of the voice in hand (turned
 * back: what was there before). PATTERNS as in FL Studio: eight loops of the melody, chosen with SELECT, changed when the
 * loop is round; one with nothing in it starts with an idea of its own, in the same key. SONG (the ENV button): all that
 * have something, in a row. The sampler's four tracks play on under them. The same voices as SLOPLER on the TrimUI Brick, small enough for the FM-1: mono, four
 * notes at once. The settings are worked out in the flash (mel_block), the samples in RAM (mel_render). Part of app.c. */
enum { MV_TUNE, MV_BASS, NMV };
enum { SC_PHRYGIAN, SC_HARMONIC, SC_MINOR, SC_RAGA, NSCALES };
static const char *const SCALE_NAME[NSCALES] = {"PHRYGIAN", "HARMONIC MIN", "MINOR", "RAGA"};
static const uint8_t SCALE[NSCALES][7] = {{0, 1, 3, 5, 7, 8, 10}, {0, 2, 3, 5, 7, 8, 11}, {0, 2, 3, 5, 7, 8, 10}, {0, 1, 4, 5, 7, 8, 11}};
static const char *const KEY_NAME[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
typedef struct { const char *name; float cut, env, dec, res, a, d, s, r, det, lev, open; } tone_t;   /* open: the filter's own attack, s */
#define NTONES 5
static const tone_t TONE[NTONES] = {
    {"BRASS", 420, 4600, 0.34f, 0.85f, 0.010f, 0.45f, 0.72f, 0.12f, 0.09f, 0.20f, 0.035f},
    {"SUPER SAW", 1500, 5200, 0.30f, 0.9f, 0.004f, 0.50f, 0.70f, 0.16f, 0.16f, 0.17f, 0.001f},
    {"DARK", 330, 1300, 0.40f, 0.7f, 0.006f, 0.60f, 0.80f, 0.20f, 0.16f, 0.20f, 0.001f},
    {"PLUCK", 260, 6200, 0.11f, 0.7f, 0.002f, 0.26f, 0.0f, 0.14f, 0.09f, 0.32f, 0.001f},
    {"PAD", 900, 900, 0.90f, 1.0f, 0.160f, 0.80f, 0.85f, 0.60f, 0.20f, 0.15f, 0.001f}};
static const char *const BASS_NAME[3] = {"808 CLEAN", "808 DIRTY", "808 ANGRY"};
static const float BASS_DRIVE[3] = {1.0f, 3.2f, 9.0f};

#define MEL_MAGIC 0x4D454C32u           /* "MEL2" */
#define TROWS 16
#define MSTEPS 32                        /* two bars at most */
#define MPATS 8
typedef struct { uint16_t tune[MSTEPS]; uint8_t len[MSTEPS], bass[MSTEPS]; } mpat_t;   /* the rows that start on a step; how long, less one
                                          * (tune: low four bits, 808: high); the 808: 0 none, else its row + 1, bit 7: it slides there */
typedef struct {                         /* what is kept (OBJ_MELODY, an object of its own: an older SLOPLER never sees it) */
    uint32_t magic;
    uint8_t key, scale, sound[NMV], level[NMV], decay[NMV], mute[NMV], cur, song;   /* level, decay: 0..100 */
    mpat_t p[MPATS];
} mel_t;
static mel_t M;
#define MP (M.p[M.cur])
static mpat_t MU;                        /* this pattern before the last idea (or clear) */
static uint8_t mu_has;
static volatile int8_t mel_next = -1;    /* the pattern asked for: from the next time round */
static uint32_t mel_org, mel_fresh;      /* the step it began on; an empty one was chosen (when): its idea is due */
static int bass_row(int s) { return (MP.bass[s] & 31) - 1; }
static int tune_len(int s) { return (MP.len[s] & 15) + 1; }
static int bass_len(int s) { return (MP.len[s] >> 4) + 1; }
static int mel_has(int k) { int i; for (i = 0; i < MSTEPS; i++) if (M.p[k].tune[i] || M.p[k].bass[i]) return 1; return 0; }
static void set_len(int voice, int s, int n) { n = n < 1 ? 0 : n > 16 ? 15 : n - 1; MP.len[s] = (uint8_t)(voice == 0 ? (MP.len[s] & 0xF0) | n : (MP.len[s] & 15) | n << 4); }
typedef struct { uint8_t on, up, seq; int16_t tag; uint32_t left, age, ph[3], inc[3]; float amp, fe, op, vel, s1, s2, g, a, da; } mv_t;
#define NTV 4
static mv_t TV[NTV];
static struct { uint8_t on, seq; int16_t tag; uint32_t left, ph; float f, to, amp, vel, kick, inc, dinc, rel, dn; } BV;
#define MBLK 64u                         /* a piece at a time: the RAM is short */
static float mel_t1[MBLK], mel_b1[MBLK];   /* the tune, the 808 */
static uint8_t mel_live;                 /* something sounds: else nothing is spent */
static int mel_skip[NMV] = {-1, -1};     /* a step recorded ahead of time: it has been heard */
static volatile uint8_t mel_quiet;       /* the UI's wish: everything lets go */

static int scale_semi(int row) { int o = 0; while (row < 0) { row += 7; o -= 12; } return SCALE[M.scale % NSCALES][row % 7] + 12 * (row / 7) + o; }
static int mel_root(void) { return M.key > 6u ? (int)M.key - 12 : (int)M.key; }
static float note_hz(float n) { return 440.0f * fm_exp2f((n - 69.0f) * (1.0f / 12.0f)); }
static uint32_t hz_inc(float f) { return (uint32_t)(f * (4294967296.0f / (float)SD_RATE)); }

/* a note on (render): left in frames (0xFFFFFFFF: until its key goes up) */
static void tune_on(int semi, float vel, uint32_t left, int tag, int seq)
{
    static uint32_t age;
    const tone_t *t = &TONE[M.sound[MV_TUNE] % NTONES];
    int i, b = 0;
    mv_t *v;
    float f = note_hz((float)(48 + mel_root() + semi));
    for (i = 0; i < NTV; i++) {
        if (!TV[i].on || (TV[i].tag == tag && tag)) { b = i; break; }
        if (TV[i].age < TV[b].age) b = i;
    }
    v = &TV[b];
    if (!v->on) { v->s1 = v->s2 = v->amp = 0; for (i = 0; i < 3; i++) v->ph[i] = seq_rand() << 8; }
    v->on = 1; v->up = 1; v->seq = (uint8_t)seq; v->tag = (int16_t)tag; v->left = left; v->age = ++age; v->vel = vel;
    v->fe = 1.0f; v->op = 0.0f;
    for (i = 0; i < 3; i++) v->inc[i] = hz_inc(f * fm_exp2f((float)(i - 1) * t->det * (1.0f / 12.0f)));
    mel_live = 1;
}
static void bass_on(int semi, float vel, uint32_t left, int tag, int seq, int slide)
{
    BV.to = note_hz((float)(24 + mel_root() + semi));
    if (!(slide && BV.on)) { BV.f = BV.to; BV.kick = 1.0f; BV.ph = 0; BV.amp = 1.0f; }
    BV.on = 1; BV.seq = (uint8_t)seq; BV.tag = (int16_t)tag; BV.left = left; BV.vel = vel; BV.rel = 1.0f;
    mel_live = 1;
}
static void mel_let(int voice, int tag)
{
    int i;
    if (voice == MV_BASS) { if (BV.tag == tag) BV.left = 0; return; }
    for (i = 0; i < NTV; i++) if (TV[i].on && TV[i].tag == tag) TV[i].left = 0;
}

/* a pattern goes round in a bar; in two when it has two, or the longest of the sampler's tracks does */
static int mel_len(void)
{
    int p, i;
    for (i = 16; i < MSTEPS; i++) if (MP.tune[i] || MP.bass[i]) return 32;
    for (p = 0; p < NPARTS; p++)
        for (i = P.part[p].seq_len - 1; i >= 16; i--) if (T.step[p][i].slice != SEQ_OFF) return 32;
    return 16;
}
static int mel_step_now(void) { return SQ.step < 0 ? -1 : (int)((SQ.count - mel_org) % (uint32_t)mel_len()); }
static void mel_make(int voice);
static void mel_go(int k)                /* another pattern (the lock held, or in the render) */
{
    M.cur = (uint8_t)(k & (MPATS - 1)); mel_next = -1; mu_has = 0; mel_skip[0] = mel_skip[1] = -1; dirty = 1;
    mel_fresh = 0;
    if (!mel_has(M.cur)) { if (SQ.running) { mel_make(MV_TUNE); mel_make(MV_BASS); } else mel_fresh = plat_ms() | 1u; }
}
static void mel_step(void)               /* (render: each step of the sequencer) */
{
    int st, r, k;
    uint32_t L = step_frames(SQ.count);
    if (!SQ.count) mel_org = 0;
    if (mel_fresh) mel_go(M.cur);        /* started before its idea was there */
    if (SQ.count && mel_step_now() == 0) {   /* round: what was asked for, or the song's next */
        k = mel_next;
        if (k < 0 && M.song) for (r = 1; r < MPATS && k < 0; r++) if (mel_has((M.cur + r) % MPATS)) k = (M.cur + r) % MPATS;
        if (k >= 0) { mel_go(k); mel_org = SQ.count; }
    }
    st = mel_step_now();
    if (st < 0) return;
    if (MP.tune[st] && !M.mute[MV_TUNE] && mel_skip[MV_TUNE] != st)
        for (r = 0; r < TROWS; r++)
            if (MP.tune[st] >> r & 1u) tune_on(scale_semi(r), 0.9f, L * (uint32_t)tune_len(st) - L / 8u, 0, 1);
    if (MP.bass[st] && !M.mute[MV_BASS] && mel_skip[MV_BASS] != st)
        bass_on(scale_semi(bass_row(st)), 1.0f, L * (uint32_t)bass_len(st) + (MP.bass[(st + bass_len(st)) % MSTEPS] >> 7 ? L / 8u : 0u) - L / 8u, 0, 1, MP.bass[st] >> 7);
    mel_skip[0] = mel_skip[1] = -1;
}

/* a block's settings (flash): the filters, the envelopes' rates */
static float mel_tr, mel_td, mel_ts, mel_tl, mel_bl, mel_bd;
static int mel_block(uint32_t n)
{
    const tone_t *t = &TONE[M.sound[MV_TUNE] % NTONES];
    float dt = (float)n * (1.0f / (float)SD_RATE), dk = 0.35f + 1.3f * (float)M.decay[MV_TUNE] * 0.01f, q;
    int i, live = 0;
    if (mel_quiet) { mel_quiet = 0; for (i = 0; i < NTV; i++) TV[i].left = 0; BV.left = 0; }
    if (!mel_live) return 0;
    mel_td = fm_expf(-1.0f / (t->d * dk * 0.4f * (float)SD_RATE));
    mel_tr = fm_expf(-1.0f / (t->r * dk * 0.4f * (float)SD_RATE));
    mel_ts = t->s;
    q = (float)M.level[MV_TUNE] * 0.01f; mel_tl = t->lev * q * q * 1.6f;
    for (i = 0; i < NTV; i++) {
        mv_t *v = &TV[i];
        float c, g;
        if (!v->on) continue;
        if (v->seq && !SQ.running) v->left = 0;
        v->da = 1.0f / (t->a * (float)SD_RATE);
        v->op += dt / t->open; if (v->op > 1.0f) v->op = 1.0f;
        c = t->cut + t->env * v->fe * v->fe * v->op * (0.45f + 0.55f * v->vel);
        if (c > 12000.0f) c = 12000.0f;
        if (v->op >= 1.0f) v->fe *= fm_expf(-dt / (t->dec * dk));
        g = fm_tanf(3.14159265f * c * (1.0f / (float)SD_RATE));
        v->g = g; v->a = 1.0f / (1.0f + g * (g + t->res));
        live = 1;
    }
    if (BV.on) {
        float dec = 0.12f * fm_exp2f((float)M.decay[MV_BASS] * 0.045f);   /* 0.12 .. 2.7 s */
        if (BV.seq && !SQ.running) BV.left = 0;
        BV.f += (BV.to - BV.f) * (1.0f - fm_expf(-dt / 0.045f));
        BV.kick *= fm_expf(-dt / 0.018f);
        BV.inc = BV.f * (1.0f + 1.8f * BV.kick) * (1.0f / (float)SD_RATE);
        BV.dn = fm_expf(-1.0f / (dec * (float)SD_RATE));
        q = (float)M.level[MV_BASS] * 0.01f; mel_bl = 0.85f * q * q; mel_bd = BASS_DRIVE[M.sound[MV_BASS] % 3u];
        live = 1;
    }
    mel_live = (uint8_t)live;
    return live;
}
/* n frames, mono, into mel_t1 and mel_b1 (RAM: nothing here calls or reads the flash) */
PLAT_RAM_CODE __attribute__((noinline)) static void mel_render(uint32_t n)
{
    const float U = 1.0f / 4294967296.0f;
    uint32_t j;
    int i, c;
    for (j = 0; j < n; j++) mel_t1[j] = mel_b1[j] = 0.0f;
    for (i = 0; i < NTV; i++) {
        mv_t *v = &TV[i];
        float s1, s2, amp, g, a, vl;
        float di[3];
        if (!v->on) continue;
        s1 = v->s1; s2 = v->s2; amp = v->amp; g = v->g; a = v->a; vl = v->vel * mel_tl;
        for (c = 0; c < 3; c++) di[c] = 1.0f / ((float)v->inc[c] * U);
        for (j = 0; j < n; j++) {
            float o = 0.0f, x, v1, v2;
            for (c = 0; c < 3; c++) {    /* a saw, its corner rounded (polyblep) */
                float p = (float)v->ph[c] * U, w = p + p - 1.0f, u = p * di[c];
                if (u < 1.0f) w -= u + u - u * u - 1.0f;
                else { u = (p - 1.0f) * di[c]; if (u > -1.0f) w -= u * u + u + u + 1.0f; }
                v->ph[c] += v->inc[c];
                o += w;
            }
            v1 = a * (s1 + g * (o - s2)); v2 = s2 + g * v1;
            s1 = v1 + v1 - s1; s2 = v2 + v2 - s2;
            if (v->left) {
                if (v->left != 0xFFFFFFFFu) v->left--;
                if (v->up) { amp += v->da; if (amp >= 1.0f) { amp = 1.0f; v->up = 0; } }
                else amp = mel_ts + (amp - mel_ts) * mel_td;
            } else amp *= mel_tr;
            x = v2 * amp * vl;
            mel_t1[j] += x;
        }
        if (!v->left && amp < 0.0006f) v->on = 0;
        v->s1 = s1; v->s2 = s2; v->amp = amp;
    }
    if (BV.on) {
        uint32_t ph = BV.ph, inc = (uint32_t)(BV.inc * 4294967296.0f);
        float amp = BV.amp, rel = BV.rel, vl = BV.vel * mel_bl, dr = mel_bd, up = dr > 1.0f ? (1.0f + dr) / dr : 1.0f;
        for (j = 0; j < n; j++) {
            float p = (float)(int32_t)ph * (1.0f / 2147483648.0f), ab = p < 0.0f ? -p : p, s = 4.0f * p * (1.0f - ab), x;   /* a sine, near enough: */
            ab = s < 0.0f ? -s : s; s = s * (0.775f + 0.225f * ab);
            ph += inc;
            if (BV.left) { if (BV.left != 0xFFFFFFFFu) BV.left--; } else rel *= 0.9988f;
            amp *= BV.dn;
            x = s * amp * rel;
            if (dr > 1.0f) { x *= dr; x = x / (1.0f + (x < 0.0f ? -x : x)) * up; }
            mel_b1[j] = x * vl;
        }
        BV.ph = ph; BV.amp = amp; BV.rel = rel;
        if (amp * rel < 0.0006f) BV.on = 0;
    }
}
/* over the parts' mix, before the delay, the reverb and the held keys: those are on it too */
static void mel_mix(sd_mix *m, uint32_t n)
{
    uint32_t j, at, k;
    if (!mel_block(n)) return;
    for (at = 0; at < n; at += k) {
    k = n - at < MBLK ? n - at : MBLK;
    PLAT_FAR(mel_render)(k);
    for (j = 0; j < k; j++) {            /* the room is the tune's, the 808 stays dry */
        float x = mel_t1[j], y = x + mel_b1[j];
        m->l[at + j] += y; m->r[at + j] += y; m->d[at + j] += x * 0.14f; m->v[at + j] += x * 0.20f;
    }
    }
}

/* ---- recording: where a key falls in the running pattern; how long it was held when it goes up ---- */
static int mel_near(void)
{
    int n = mel_len(), s = mel_step_now();
    if (!SQ.running || s < 0) return -1;
    if (P.clock != CLK_INT || SQ.frames_to_next >= step_frames(SQ.count) / 2u || (s + 1 == n && (mel_next >= 0 || M.song))) return s;
    return (s + 1) % n;
}
static void mel_put(int voice, int st, int row, int slide)
{
    if (row < 0 || row >= TROWS) return;
    if (voice == MV_TUNE) { if (!MP.tune[st]) set_len(voice, st, 2); MP.tune[st] |= (uint16_t)(1u << row); }
    else { MP.bass[st] = (uint8_t)((row + 1) | (slide ? 128 : 0)); set_len(voice, st, 2); }
    if (st != mel_step_now()) mel_skip[voice] = st;
    dirty = 1;
}
static void mel_held(int voice, int st, uint32_t ms)
{
    int len = (int)((float)ms * (float)SD_RATE * 0.001f / (float)step_frames(0) + 0.5f), i, n = mel_len();
    len = len < 1 ? 1 : len > 16 ? 16 : len;
    for (i = 1; i < len; i++) {          /* until the next note of its own */
        int s = (st + i) % n;
        if (voice == MV_TUNE ? MP.tune[s] != 0 : MP.bass[s] != 0) break;
    }
    set_len(voice, st, i);
}

/* ---- ideas: figures GameFace's own songs are made of. The tune: the root, held, then a semitone (the scale's next
 * step) up, in octaves. The 808: the root under the kick, now and then the step above, an octave, a slide ---- */
static void mel_wipe(int voice) { int i; for (i = 0; i < MSTEPS; i++) { if (voice == MV_TUNE) MP.tune[i] = 0; else MP.bass[i] = 0; set_len(voice, i, 1); } }
static void mel_keep(void) { MU = MP; mu_has = 1; }
static void mel_make(int voice)
{
    static const struct { uint8_t at[4], up[4], n; } TF[6] = {
        {{0, 12}, {0, 1}, 2}, {{0, 6, 12}, {0, 0, 1}, 3}, {{0, 3, 6, 12}, {0, 0, 1, 0}, 4},
        {{0, 8, 14}, {0, 1, 0}, 3}, {{0, 4, 12}, {4, 1, 0}, 3}, {{0, 10, 12}, {0, 2, 1}, 3}};
    static const uint16_t BF[8] = {0x0001, 0x0041, 0x1001, 0x4410, 0x1041, 0x4009, 0x0481, 0x5001};   /* bit = step */
    int n = mel_len(), b, i, base, oct;
    mel_wipe(voice);
    base = seq_rand() % 3u ? 0 : 7; oct = seq_rand() % 3u != 0u;
    if (voice == MV_TUNE) {
        int k = (int)(seq_rand() % 6u);
        for (b = 0; b < n; b += 16) for (i = 0; i < TF[k].n; i++) {
            int at = b + TF[k].at[i], r = base + TF[k].up[i], e = i + 1 < TF[k].n ? TF[k].at[i + 1] : 16;
            MP.tune[at] = (uint16_t)(1u << r | (oct && r + 7 < TROWS ? 1u << (r + 7) : 0u));
            set_len(voice, at, e - TF[k].at[i]);
        }
    } else {
        uint16_t w = BF[seq_rand() % 8u];
        int last = -1;
        for (b = 0; b < n; b += 16) for (i = 0; i < 16; i++) if (w >> i & 1u) {
            uint32_t x = seq_rand() % 10u;
            int at = b + i;
            MP.bass[at] = (uint8_t)(1 + (i == 0 || x < 6u ? 0 : x < 8u ? 1 : x == 8u ? 7 : 2));
            set_len(voice, at, 2 + (int)(seq_rand() % 3u));
            if (last >= 0 && MP.bass[at] != (MP.bass[last] & 127) && at - last <= 16 && seq_rand() % 2u) { set_len(voice, last, at - last); MP.bass[at] |= 128u; }
            last = at;
        }
    }
    M.mute[voice] = 0;
    dirty = 1;
}
static void mel_idea(int voice) { uint32_t f = plat_lock(); mel_fresh = 0; mel_keep(); mel_make(voice); plat_unlock(f); }
/* turned back: what was there before the idea; again (nothing to go back to): empty, and that too can be undone */
static int mel_back(int voice)
{
    uint32_t f = plat_lock();
    int r = mu_has;
    mel_fresh = 0;
    if (mu_has) { MP = MU; mu_has = 0; }
    else { mel_keep(); mel_wipe(voice); }
    plat_unlock(f);
    dirty = 1;
    return r;
}
/* SELECT: the pattern before, the next. Playing: when this one is round; stopped: at once */
static int mel_ask(int d)
{
    uint32_t f = plat_lock();
    int k = ((mel_next >= 0 ? mel_next : M.cur) + (d > 0 ? 1 : MPATS - 1)) % MPATS;
    if (!SQ.running) mel_go(k); else mel_next = (int8_t)(k == M.cur ? -1 : k);
    plat_unlock(f);
    return k;
}
static void mel_tick(void)               /* (main loop) stopped: what was asked for comes; an empty one rested on gets its idea */
{
    uint32_t f = plat_lock();
    if (!SQ.running && !SQ.want_start) {
        if (mel_next >= 0) mel_go(mel_next);
        if (mel_fresh && plat_ms() - mel_fresh > 600u) { mel_fresh = 0; mel_make(MV_TUNE); mel_make(MV_BASS); }
    }
    plat_unlock(f);
}
static void mel_defaults(void)
{
    memset(&M, 0, sizeof M);
    M.magic = MEL_MAGIC; M.scale = SC_PHRYGIAN;
    M.level[MV_TUNE] = 70; M.level[MV_BASS] = 85; M.decay[MV_TUNE] = 50; M.decay[MV_BASS] = 65; M.sound[MV_BASS] = 1;
}
static void mel_load(void)
{
    int i;
    if (plat_store_load(OBJ_MELODY, &M, sizeof M) != (int)sizeof M || M.magic != MEL_MAGIC) { mel_defaults(); return; }
    M.key %= 12u; M.scale %= NSCALES;
    for (i = 0; i < NMV; i++) { if (M.level[i] > 100u) M.level[i] = 80; if (M.decay[i] > 100u) M.decay[i] = 50; M.mute[i] &= 1u; }
    M.sound[MV_TUNE] %= NTONES; M.sound[MV_BASS] %= 3u;
    M.cur %= MPATS; M.song &= 1u;
    { int k; for (k = 0; k < MPATS; k++) for (i = 0; i < MSTEPS; i++) if ((M.p[k].bass[i] & 127u) > TROWS) M.p[k].bass[i] = 0; }
}
