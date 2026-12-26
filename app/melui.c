/* SPDX-License-Identifier: MPL-2.0 */
/* MELODY's page (the ARP button): the white keys are the scale's steps, the picture is what is written. Part of ui.c. */
static struct { uint8_t voice; int8_t st[NKEYS]; uint8_t v1[NKEYS], pat[NKEYS]; uint32_t at[NKEYS]; } MK;   /* a key held: its voice + 1, where it was recorded */
static const uint16_t MEL_COL[NMV] = {C_SAW, C_808};
static const char *const MEL_NAME[NMV] = {"TUNE", "808"};
static const ctl_t *mel_ctl(int i)
{
    static const ctl_t C[6] = {{"SOUND", SP(SP_MSOUND)}, {"IDEA", SP(SP_MIDEA)}, {"LEVEL", SP(SP_MLEVEL)}, {"DECAY", SP(SP_MDECAY)},
                               {"KEY", SP(SP_MKEY)}, {"SCALE", SP(SP_MSCALE)}};
    return &C[i];
}
static int mel_text(int id, char *t)     /* 1: one of these */
{
    int v = MK.voice;
    switch (id) {
    case SP_MSOUND: t_put(t, v == MV_TUNE ? TONE[M.sound[v] % NTONES].name : BASS_NAME[M.sound[v] % 3u]); return 1;
    case SP_MIDEA: t_put(t, mu_has ? "< BACK   NEW >" : "< CLEAR   NEW >"); return 1;
    case SP_MLEVEL: t_put(t_int(t, M.level[v]), "%"); return 1;
    case SP_MDECAY: t_put(t_int(t, M.decay[v]), "%"); return 1;
    case SP_MKEY: t_put(t, KEY_NAME[M.key % 12u]); return 1;
    case SP_MSCALE: t_put(t, SCALE_NAME[M.scale % NSCALES]); return 1;
    }
    return 0;
}
static void say_pattern(int k, int soon) { char t[16]; t_int(t_put(t, "PATTERN "), k + 1); app_say(t, soon ? "WHEN THIS IS ROUND" : ""); }
/* the eight patterns, as numbers: here, coming (blinks), has something, empty */
static void draw_pats(int x, int y, int w, int cur, int next, uint32_t used)
{
    int i;
    char t[4];
    for (i = 0; i < 8; i++) {
        int on = i == cur || (i == next && (plat_ms() / 200u & 1u));
        card(x + i * w, y, w - 2, 13, on ? C_GO : C_LINE);
        t_int(t, i + 1);
        cv_text(x + i * w + (w - 2 - text_w(&FONT_XS, t)) / 2, y, &FONT_XS, t, on ? C_BLACK : used >> i & 1u ? C_WHITE : C_DIM);
    }
}
static uint32_t mel_used(void) { uint32_t u = 0; int i; for (i = 0; i < MPATS; i++) u |= (uint32_t)mel_has(i) << i; return u; }
static uint8_t mel_add(uint8_t v, int d) { int x = v + d; return (uint8_t)(x < 0 ? 0 : x > 100 ? 100 : x); }
static int mel_turn(int id, int d)
{
    char t[32];
    int v = MK.voice, n = v == MV_TUNE ? NTONES : 3, one = d > 0 ? 1 : -1;
    static uint32_t last;                /* an idea a turn, not one a detent */
    switch (id) {
    case SP_MSOUND: M.sound[v] = (uint8_t)((M.sound[v] + n + one) % n); break;
    case SP_MIDEA:
        if (plat_ms() - last < 250u) { last = plat_ms(); return 1; }
        last = plat_ms();
        if (d > 0) { mel_idea(v); app_say("NEW IDEA", MEL_NAME[v]); }
        else app_say(mel_back(v) ? "BACK" : "CLEARED", mu_has ? "TURN AGAIN: BACK" : "AS IT WAS");
        ui.vis = 1;
        return 1;
    case SP_MLEVEL: M.level[v] = mel_add(M.level[v], d * 2); break;
    case SP_MDECAY: M.decay[v] = mel_add(M.decay[v], d * 2); break;
    case SP_MKEY: M.key = (uint8_t)((M.key + 12 + one) % 12); break;
    case SP_MSCALE: M.scale = (uint8_t)((M.scale + NSCALES + one) % NSCALES); break;
    default: return 0;
    }
    dirty = 1; ui.vis = 1;
    mel_text(id, t);
    app_say(id == SP_MSOUND ? "SOUND" : id == SP_MLEVEL ? "LEVEL" : id == SP_MDECAY ? "DECAY" : id == SP_MKEY ? "KEY" : "SCALE", t);
    return 1;
}
static void mel_key_down(uint32_t k, int w, int vel)
{
    int v = MK.voice, tag = (int)k + 100, semi = scale_semi(w) + 12 * ui.octave, st = -1, i, slide = 0;
    if (v == MV_BASS) for (i = 0; i < NKEYS; i++) if (MK.v1[i] == MV_BASS + 1) slide = 1;   /* one 808 key held, another pressed: it slides there */
    MK.v1[k] = (uint8_t)(v + 1);
    ev_push(v == MV_TUNE ? EV_TUNE : slide ? EV_SLIDE : EV_BASS, 0, 0, vel, semi, tag);
    if (SQ.rec && ui.octave == 0 && (st = mel_near()) >= 0) { uint32_t f = plat_lock(); mel_put(v, st, w, slide); plat_unlock(f); ui.vis = 1; }
    else if (SQ.rec && SQ.running) app_say("RECORD", "AT OCTAVE 0");
    MK.st[k] = (int8_t)st; MK.pat[k] = M.cur; MK.at[k] = plat_ms();
}
static void mel_key_up(uint32_t k)
{
    int v = MK.v1[k] - 1;
    MK.v1[k] = 0;
    ev_push(EV_LET, v, 0, 0, 0, (int)k + 100);
    if (MK.st[k] >= 0 && MK.pat[k] == M.cur) { uint32_t f = plat_lock(); mel_held(v, MK.st[k], plat_ms() - MK.at[k]); plat_unlock(f); ui.vis = 1; }
}
/* the roll: sixteen steps of the page that plays, sixteen steps of the scale, both voices (the one in hand bright) */
static int mel_page(void) { int s = SQ.running ? mel_step_now() : -1; return s < 0 ? 0 : s / 16; }
static void draw_mel(void)
{
    int i, r, pg = mel_page(), st = SQ.running ? mel_step_now() : -1, v;
    cv_begin(240, VIS_H, C_BLACK);
    for (v = 0; v < NMV; v++) {
        card(4 + v * 40, 0, 36, 13, v == MK.voice ? C_GO : C_LINE);
        cv_text(22 + v * 40 - text_w(&FONT_XS, MEL_NAME[v]) / 2, 0, &FONT_XS, MEL_NAME[v], v == MK.voice ? C_BLACK : MEL_COL[v]);
        if (M.mute[v]) cv_rect(8 + v * 40, 6, 28, 1, v == MK.voice ? C_BLACK : C_GO);
    }
    draw_pats(92, 0, 18, M.cur, mel_next, mel_used());
    for (r = 0; r < TROWS; r++)
        for (i = 0; i < 16; i++) cv_rect(2 + i * 15, 97 - r * 5, 14, 4, r % 7 == 0 ? C_LINE : i % 4 ? GREY(16) : C_CARD);
    if (st >= 0) cv_rect(2 + st % 16 * 15, 17, 14, 85, shade(C_GO, 3));
    for (v = NMV; v-- > 0;) {
        int w = v ^ MK.voice ^ 1;        /* the voice in hand last: on top */
        for (i = 0; i < 16; i++) for (r = 0; r < TROWS; r++) {
            int s = pg * 16 + i, on = w == MV_TUNE ? MP.tune[s] >> r & 1 : bass_row(s) == r, len, x;
            if (!on) continue;
            len = w == MV_TUNE ? tune_len(s) : bass_len(s);
            x = len * 15 - 2; if (x > 238 - i * 15) x = 238 - i * 15;
            cv_rect(2 + i * 15, 97 - r * 5, x, 4, M.mute[w] ? C_DIM : w == MK.voice ? MEL_COL[w] : shade(MEL_COL[w], 3));
        }
    }
    if (!mel_has(M.cur)) cv_text(20, 50, &FONT_XS, mel_fresh ? "..." : "PLAY THE WHITE KEYS. PRESET: AN IDEA", C_WHITE);
    cv_blit(0, VIS_Y);
}
