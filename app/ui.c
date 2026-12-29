/* SPDX-License-Identifier: MPL-2.0 */
/* SLOPLER's panel and screen. Part of app.c (the unity build): the state (P, T, E, SL, SQ, N) is in scope.
 *
 * One kit of four parts. Four pages, six controls each (ALGO, PRESET on the first row, K1..K4 on the second):
 *   HOME  ALGO how the sample plays: LOOP SYNCED, LOOP, NONE (whole, once), AT HITS (its cuts), 2..16 even slices;
 *         PRESET the sample: the whole library, browsed (a preview plays at once; rest on one and it is kept),
 *         K1 level, K2 decay, K3 the kit's pitch, K4 reverb send
 *   FX    ALGO the kit's colour (drive, fold, crush), PRESET its amount, K1 the part's delay send, K2 the delay's time
 *         (in beats), K3 its feedback, K4 the reverb's size
 *   SEQ   white keys: the 16 steps of the page (OCT- / OCT+ the page): a tap places the pick there (again: removes
 *         it); hold one: K1..K4 its slice, velocity, pitch, ratchets, PRESET its chance. Hold SEL: the keys are
 *         pads again (audition, pick). ALGO rotates, PRESET fills the track from the sample's own timing (left:
 *         clears), K1 tempo, K2 swing, K3 the part's length, K4 the step
 *   GLO   ALGO a kit from the server (SAVE loads it into the four parts), PRESET MIDI channel, K1 clock, K2 the
 *         kit's tuning, K3 the colours
 * Keys: white, the part's slices (or the sample across the keys when it has none); what you play is the pick.
 * Black 1..4: the parts (pick, hear); black 5..11: roll 1/8, 1/16, 1/32, reverse, half speed, tape stop, delay throw
 * (held). Hold a slice and turn LEVEL, DECAY or REVERB: that slice's own (HOME while holding it clears them).
 *   MELODY (the ARP button; again: TUNE / 808) the white keys are steps of the scale: ALGO the sound, PRESET a new idea
 *         (back: as it was), K1 level, K2 decay, K3 the key, K4 the scale; REC writes what is played (melui.c);
 *         SELECT the pattern, ENV the song, SEL undo
 * Linked to SLOPLER on the Brick the panel is link.c's.
 * Buttons: PLAY, REC (keys into the running sequencer), SAVE (now; it saves by itself too), EDIT mutes the part,
 * LFO taps the tempo. MASTER is the volume. */

enum { PG_HOME, PG_FX, PG_SEQ, PG_GLO, PG_MEL, PG_N };
static const char *const PAGE_NAME[PG_N] = {"HOME", "FX", "SEQ", "GLOBAL", "MELODY"};

/* a control: what it changes and how it shows */
enum { KD_NONE, KD_F, KD_I, KD_PF, KD_PU8, KD_PU16, KD_SPECIAL, KD_PART8, KD_BF };   /* F, I: the part's sound (sd_params);
                                         * PF, PU8, PU16: the project's; PART8: the part's own (part_t); BF: the bus's */
enum { FMT_CENT, FMT_PCT, FMT_SEMI, FMT_INT, FMT_MS, FMT_SEC, FMT_ONOFF, FMT_LIST, FMT_BPM, FMT_HZ, FMT_BITS, FMT_SIGNED };
typedef struct {
    const char *name;
    uint8_t kind, fmt, lock;             /* lock: a slice may have its own value */
    uint16_t off;
    float lo, hi, step;
    const char *const *labels;
} ctl_t;
#define SP(id) KD_SPECIAL, 0, 0, (uint16_t)(id), 0, 0, 0, 0
enum { SP_SLICES, SP_SAMPLE, SP_ROTATE, SP_FILL, SP_KIT, SP_THEME, SP_STEP_SLICE, SP_STEP_VEL, SP_STEP_PITCH,
       SP_STEP_RATCHET, SP_STEP_CHANCE, SP_DECAY, SP_MSOUND, SP_MIDEA, SP_MLEVEL, SP_MDECAY, SP_MKEY, SP_MSCALE, SP_NONE };

static const char *const CLOCK_NAME[] = {"INTERNAL", "MIDI"};
static const char *const DIV_NAME[] = {"1/8", "1/16", "1/32"};
static const char *const MIDI_CH_NAME[] = {"OMNI", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13",
                                           "14", "15", "16"};
static const char *const THEME_NAME[] = {"GREEN", "AMBER", "CYAN", "RED", "MONO"};
static const char *const COLOUR_NAME[] = {"OFF", "DRIVE", "FOLD", "CRUSH"};

/* per page: ALGO, PRESET, K1, K2, K3, K4 */
static const ctl_t CTL[PG_N][6] = {
    /* HOME */ {{"PLAYS AS", SP(SP_SLICES)}, {"SAMPLE", SP(SP_SAMPLE)},
                {"LEVEL", KD_F, FMT_PCT, 1, offsetof(sd_params, level), 0, 1, 0.01f, 0},
                {"DECAY", SP(SP_DECAY)},
                {"PITCH", KD_PF, FMT_SEMI, 0, offsetof(project_t, kit_pitch), -24, 24, 1.0f, 0},
                {"REVERB", KD_F, FMT_PCT, 1, offsetof(sd_params, send_rv), 0, 1, 0.02f, 0}},
    /* FX */ {{"COLOUR", KD_PU8, FMT_LIST, 0, offsetof(project_t, colour), 0, COLOUR_N - 1, 1, COLOUR_NAME},
              {"AMOUNT", KD_PF, FMT_PCT, 0, offsetof(project_t, colour_amt), 0, 1, 0.02f, 0},
              {"DELAY", KD_F, FMT_PCT, 1, offsetof(sd_params, send_dly), 0, 1, 0.02f, 0},
              {"TIME", KD_PU8, FMT_LIST, 0, offsetof(project_t, delay_sync), 1, NDSYNC - 1, 1, DSYNC_NAME},
              {"FEEDBACK", KD_BF, FMT_PCT, 0, offsetof(sd_params, delay_fb), 0, 0.95f, 0.02f, 0},
              {"SIZE", KD_BF, FMT_PCT, 0, offsetof(sd_params, rv_size), 0, 1, 0.02f, 0}},
    /* SEQ (no step held) */ {{"ROTATE", SP(SP_ROTATE)}, {"FILL / CLEAR", SP(SP_FILL)},
              {"TEMPO", KD_PU16, FMT_BPM, 0, offsetof(project_t, bpm10), 400, 2500, 10, 0},
              {"SWING", KD_PU8, FMT_INT, 0, offsetof(project_t, swing), 0, 75, 1, 0},
              {"LENGTH", KD_PART8, FMT_INT, 0, offsetof(part_t, seq_len), 1, SEQ_MAX, 1, 0},
              {"STEP", KD_PU8, FMT_LIST, 0, offsetof(project_t, div), 0, 2, 1, DIV_NAME}},
    /* GLO */ {{"KIT", SP(SP_KIT)},
               {"MIDI CH", KD_PU8, FMT_LIST, 0, offsetof(project_t, midi_ch), 0, 16, 1, MIDI_CH_NAME},
               {"CLOCK", KD_PU8, FMT_LIST, 0, offsetof(project_t, clock), 0, 1, 1, CLOCK_NAME},
               {"TUNE", KD_PF, FMT_CENT, 0, offsetof(project_t, kit_fine), -100, 100, 1, 0},
               {"", SP(SP_NONE)}, {"", SP(SP_NONE)}},
};
static const ctl_t CTL_STEP[6] = {      /* SEQ with a step held */
    {"", SP(SP_NONE)}, {"CHANCE", SP(SP_STEP_CHANCE)}, {"SLICE", SP(SP_STEP_SLICE)}, {"VELOCITY", SP(SP_STEP_VEL)},
    {"PITCH", SP(SP_STEP_PITCH)}, {"RATCHET", SP(SP_STEP_RATCHET)}};

static struct {
    int page, octave, seq_page;
    uint32_t keys, btn;
    int held_white;                      /* the white key held (a slice, or a step), -1 none */
    uint8_t held_edited;                 /* a knob turned while it was held */
    uint8_t held_was_on;                 /* the step had the pick when its key went down */
    char msg[2][24];
    uint32_t msg_until;
    uint8_t redraw, full, vis;           /* vis: the page's picture again (a change it shows) */
    int last_ctl;                        /* the control turned last (lit), -1 */
    uint32_t ctl_at;
    int pick_slice;                      /* the pick: the current part's slice (or SD_MAX_SLICES: the whole) */
    /* the library browser (HOME's PRESET): entry 0..1 the demo's samples, 2.. the server's samples */
    int br_idx, br_part, br_wait;        /* the entry shown, for which part; 1 a fetch is due once it rests */
    uint32_t br_at;                      /* the last turn */
    int br_have;                         /* the entry whose preview plays (-1 none) */
    int br_ov;                           /* the entry whose picture was asked */
    uint32_t br_ov_at;
    int kit_sel;                         /* GLOBAL's KIT: the server's kit entries */
    uint32_t tap_at[4], taps;            /* tap tempo (LFO) */
    uint8_t was_dirty;
    uint32_t dirty_at;
} ui;

static int ui_page(void) { return ui.page; }
static const ctl_t *mel_ctl(int i);     /* melui.c */
static int mel_text(int id, char *t);
static int mel_turn(int id, int d);
static int sel_held(void) { return (int)(ui.btn >> B_SEL & 1u); }

static const ctl_t *ctl_of(int i)       /* control i (0 ALGO, 1 PRESET, 2..5 K1..K4) on this page */
{
    if (ui.page == PG_SEQ && ui.held_white >= 0 && !sel_held())
        return &CTL_STEP[i];
    if (ui.page == PG_MEL)
        return mel_ctl(i);
    return &CTL[ui.page][i];
}

/* ------------------------------------------------------------------ text --- */
static char *t_put(char *d, const char *s) { while (*s) *d++ = *s++; *d = 0; return d; }
static char *t_int(char *d, int32_t v)
{
    char t[12];
    int n = 0;
    uint32_t u = (uint32_t)(v < 0 ? -v : v);
    if (v < 0)
        *d++ = '-';
    do
        t[n++] = (char)('0' + u % 10u);
    while ((u /= 10u) && n < 11);
    while (n)
        *d++ = t[--n];
    *d = 0;
    return d;
}
static char *t_fix(char *d, float v, int dec)   /* v with dec decimals (0..2) */
{
    int32_t m = dec == 2 ? 100 : dec == 1 ? 10 : 1, x = (int32_t)(v * (float)m + (v < 0 ? -0.5f : 0.5f));
    if (x < 0) { *d++ = '-'; x = -x; }
    d = t_int(d, x / m);
    if (dec) { *d++ = '.'; x %= m; if (dec == 2 && x < 10) *d++ = '0'; d = t_int(d, x); }
    return d;
}

void app_say(const char *a, const char *b)
{
    uint32_t i;
    char t[48];
    for (i = 0; i < 23u && a && a[i]; i++)
        ui.msg[0][i] = a[i];
    ui.msg[0][i] = 0;
    for (i = 0; i < 23u && b && b[i]; i++)
        ui.msg[1][i] = b[i];
    ui.msg[1][i] = 0;
    ui.msg_until = plat_ms() + 1200u;
    ui.redraw = 1;
    if (ann_on()) {                      /* and to a screen reader */
        char *q = t_put(t, ui.msg[0]);
        if (ui.msg[1][0]) { q = t_put(q, " "); t_put(q, ui.msg[1]); }
        ann_say(t, 0, ANN_NOW);
    }
}

/* ------------------------------------------------------------ values --- */
static int nslices(void) { return PP.slices >= 2 ? PP.slices : 1; }
static int sliced(void) { return PP.slices >= 2; }
static int slice_of_key(int w) { return w < nslices() ? w : -1; }    /* white key w -> slice (or none) */

/* the slice whose own value a control edits: a slice key held on HOME or FX (else -1: the part's) */
static int lock_slice(const ctl_t *c)
{
    if (c->lock && ui.held_white >= 0 && ui.page != PG_SEQ && sliced() && slice_of_key(ui.held_white) >= 0)
        return slice_of_key(ui.held_white);
    return -1;
}
static float ctl_get(const ctl_t *c, int *locked)
{
    int s = lock_slice(c);
    uint32_t bits;
    *locked = 0;
    if (c->kind == KD_F || c->kind == KD_I) {
        if (s >= 0 && sd_lock_get(&E.in[cur_part], s, c->off, &bits)) {
            *locked = 1;
            if (c->kind == KD_F) { float f; memcpy(&f, &bits, 4); return f; }
            return (float)(int32_t)bits;
        }
        if (c->kind == KD_F) return *(const float *)((const uint8_t *)&PP + c->off);
        return (float)*(const int32_t *)((const uint8_t *)&PP + c->off);
    }
    if (c->kind == KD_PF) return *(const float *)((const uint8_t *)&P + c->off);
    if (c->kind == KD_PU8) return (float)*((const uint8_t *)&P + c->off);
    if (c->kind == KD_PU16) return (float)*(const uint16_t *)((const uint8_t *)&P + c->off);
    if (c->kind == KD_BF) return *(const float *)((const uint8_t *)&P.bus + c->off);
    if (c->kind == KD_PART8) return (float)*((const uint8_t *)&PART + c->off);
    return 0;
}
static void ctl_set(const ctl_t *c, float v)
{
    int s = lock_slice(c);
    v = v < c->lo ? c->lo : v > c->hi ? c->hi : v;
    if (c->kind == KD_F || c->kind == KD_I) {
        if (s >= 0) {                    /* the slice's own value (no more than a save keeps: PROJ_LOCKS in all) */
            uint32_t f, bits, total = 0;
            int q, z;
            if (!sd_lock_get(&E.in[cur_part], s, c->off, &bits)) {
                for (q = 0; q < NPARTS; q++) for (z = 0; z < SD_MAX_SLICES; z++) total += E.in[q].nlock[z];
                if (total >= PROJ_LOCKS || E.in[cur_part].nlock[s] >= SD_LOCKS) { app_say("LOCKS FULL", "HOME CLEARS A SLICE'S"); return; }
            }
            f = plat_lock();
            if (c->kind == KD_F) sd_lock_set(&E.in[cur_part], s, c->off, &v);
            else { int32_t i = (int32_t)(v + (v < 0 ? -0.5f : 0.5f)); sd_lock_set(&E.in[cur_part], s, c->off, &i); }
            plat_unlock(f);
        } else if (c->kind == KD_F)
            *(float *)((uint8_t *)&PP + c->off) = v;
        else
            *(int32_t *)((uint8_t *)&PP + c->off) = (int32_t)(v + (v < 0 ? -0.5f : 0.5f));
    } else if (c->kind == KD_PF)
        *(float *)((uint8_t *)&P + c->off) = v;
    else if (c->kind == KD_PU8)
        *((uint8_t *)&P + c->off) = (uint8_t)(v + 0.5f);
    else if (c->kind == KD_PU16)
        *(uint16_t *)((uint8_t *)&P + c->off) = (uint16_t)(v + 0.5f);
    else if (c->kind == KD_BF)
        *(float *)((uint8_t *)&P.bus + c->off) = v;
    else if (c->kind == KD_PART8)
        *((uint8_t *)&PART + c->off) = (uint8_t)(v + 0.5f);
    dirty = 1;
}

static void val_text(const ctl_t *c, float v, char *t)
{
    int iv = (int)(v + (v < 0 ? -0.5f : 0.5f));
    switch (c->fmt) {
    case FMT_PCT: t = t_int(t, (int32_t)(v * 100.0f + 0.5f)); t_put(t, "%"); break;
    case FMT_CENT: if (iv > 0) *t++ = '+'; t = t_int(t, iv); t_put(t, " CENT"); break;
    case FMT_SEMI: if (iv > 0) *t++ = '+'; t = t_int(t, iv); t_put(t, " ST"); break;
    case FMT_SIGNED: if (v > 0.005f) *t++ = '+'; t_fix(t, v, 2); break;
    case FMT_MS: t = t_int(t, iv); t_put(t, " MS"); break;
    case FMT_SEC: if (v < 1.0f) { t = t_int(t, (int32_t)(v * 1000.0f + 0.5f)); t_put(t, " MS"); } else { t = t_fix(t, v, 2); t_put(t, " S"); } break;
    case FMT_ONOFF: case FMT_LIST: t_put(t, c->labels && iv >= 0 && iv <= (int)c->hi ? c->labels[iv] : "?"); break;
    case FMT_BPM: t_fix(t, v * 0.1f, 1); break;
    case FMT_HZ: t = t_fix(t, v, v < 10.0f ? 2 : 1); t_put(t, " HZ"); break;
    case FMT_BITS: t_fix(t, v, 1); break;
    default: t_int(t, iv);
    }
}

/* ------------------------------------------------------------ the library --- */
/* entries: the demo's two samples, then the server's one-sample entries (its kits are GLOBAL's) */
#define BR_DEMO 2
static int br_count(void)
{
    int i, n = BR_DEMO;
    for (i = 0; i < N.listed; i++) if (N.kit[i].nsamples <= 1u) n++;
    return n;
}
static int br_net(int e)                /* entry e -> the server's index, -1 for a demo sample */
{
    int i, n = BR_DEMO;
    if (e < BR_DEMO) return -1;
    for (i = 0; i < N.listed; i++) if (N.kit[i].nsamples <= 1u && n++ == e) return i;
    return -1;
}
/* the browser's second line: where in the list, and what a hub loop is (it comes at the song's tempo and key, so its
 * bars and its role are what tell two apart): "3/8 2 BARS DRUMS" */
static void br_info(char *t, int e, int n)
{
    static const char *const ROLE[] = { "DRUMS", "BASS", "KEYS", "PAD", "LEAD", "VOCAL", "FX" };
    int k = br_net(e), r;
    char *q = t_int(t_put(t_int(t, e + 1), "/"), n);
    if (k < 0) { t_put(q, " DEMO"); return; }
    q = t_int(t_put(q, " "), N.kit[k].bars);
    q = t_put(q, N.kit[k].bars == 1u ? " BAR" : " BARS");
    for (r = 0; r < 7; r++)
        if (N.kit[k].roles >> r & 1u) { t_put(t_put(q, " "), ROLE[r]); break; }
}
static const char *br_name(int e) { int k = br_net(e); return k >= 0 ? N.kit[k].name : e == 0 ? "DEMO BREAK" : "DEMO STAB"; }
static int same_name(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }
static int kit_count(void) { int i, n = 0; for (i = 0; i < N.listed; i++) n += N.kit[i].nsamples > 1u; return n; }
static int kit_net(int e) { int i, n = 0; for (i = 0; i < N.listed; i++) if (N.kit[i].nsamples > 1u && n++ == e) return i; return -1; }

/* a part takes a new sample: the engine plays it from the next block, its slices are its cuts */
static void part_sample_changed(int part)
{
    slot_cuts(part, 0);
    P.part[part].play = PLAY_ONESHOT;
    P.part[part].p.voices = 2;
    ev_push(EV_SAMPLE, part, 0, 0, 0, 0);
    if (part == cur_part) { cur_slice = 0; ui.pick_slice = sliced() ? 0 : SD_MAX_SLICES; }
    ui.vis = 1;
    ui.redraw = 1;
    dirty = 1;
}
/* a part plays its sample LOOP SYNCED (forward, at the song's tempo: a hub loop comes at it, ratio 1) */
static void part_loop_synced(int part)
{
    part_t *pt = &P.part[part];
    pt->p.loop = SD_LOOP_FWD;
    pt->sync = 1;
    pt->play = PLAY_GATE;
    pt->p.voices = 1;
    pt->p.slices = 0;
    pt->p.marked = 0;
}
static uint32_t aud_until[NPARTS];       /* a looped part heard: let go at this time (0: none) */
/* hold_ms: how long a gated part sounds (0: a beat of it) */
static void audition_for(int part, int slice, uint32_t hold_ms)
{
    const sd_params *p = &P.part[part].p;
    int gate = P.part[part].play == PLAY_GATE;
    ev_push(EV_HIT, part, p->slices >= 2 ? slice : 0, 105, 0, gate ? 64 : 0);
    if (gate) aud_until[part] = plat_ms() + (hold_ms ? hold_ms : (uint32_t)(60000.0f / seq_bpm())) + 1u;   /* (a loop heard: a beat of it) */
}
static void audition(int part, int slice) { audition_for(part, slice, 0); }
static void audition_step(void)         /* once a frame: the auditions of looped parts let go after their beat */
{
    uint32_t now = plat_ms();
    int k;
    for (k = 0; k < NPARTS; k++)
        if (aud_until[k] && (int32_t)(now - aud_until[k]) >= 0) { aud_until[k] = 0; ev_push(EV_RELEASE, k, 0, 0, 0, 64); }
}

/* how a part played before a browse began: back when the browse ends on its own sample (a keep that failed, the
 * preview left), so a loop kept LOOP SYNCED with its cuts is the same loop after a browse that took nothing */
static part_t br_saved;
static int br_saved_part = -1;
static void br_restore(int part)
{
    uint32_t f;
    if (br_saved_part != part) return;
    f = plat_lock();
    P.part[part] = br_saved;
    plat_unlock(f);
}

/* net.c: a part's own sectors are about to be erased (its sample loads over them): it plays the demo meanwhile */
static void net_part_quiet(int part)
{
    uint32_t f = plat_lock();
    slot_demo(&SL[part], part & 1);
    if (pv_part == part) pv_part = -1;
    sd_set_sample(&E, part, &SL[part].s.s);
    plat_unlock(f);
}

/* net.c: a keep did not land (cut, refused, no room): the part plays its own sample again, whole (a keep goes into
 * free sectors, so that sample was never touched), and says so */
static void net_keep_failed(int part)
{
    char t[48];
    if (pv_part == part) {
        pv_part = -1;
        ui.br_have = -1;
        br_restore(part);
        ev_push(EV_SAMPLE, part, 0, 0, 0, 0);
    }
    ui.vis = 1;
    ui.redraw = 1;
    t_put(t_put(t, "LOAD FAILED: "), N.why);
    app_say(t, SL[part].s.name);
}

/* net.c: a fetch is done. A preview: the part plays it now (its kept sample comes back if the browse moves on); a
 * whole sample (or a kit, part -1: its first four samples, one to a part): kept, the slot table saved */
static void net_done(int part, int preview, uint32_t off, uint32_t size)
{
    int k;
    if (preview) {
        uint32_t f;
        if (part != ui.br_part || !ui.br_wait || N.dl_kit != br_net(ui.br_idx)) return;   /* (moved on meanwhile) */
        {
            static slot_t chk;           /* (a kit the engine can't play never reaches the render) */
            if (slot_from(&chk, preview_ram, size, 0) != 0) return;
        }
        f = plat_lock();                 /* (the render reads the slot: swapped whole, the engine on it at once) */
        slot_from(&PV, preview_ram, size, 0);
        PV.src = SLOT_POOL;              /* (a preview: what a keep turns into) */
        pv_part = part;
        sd_set_sample(&E, part, &PV.s.s);
        plat_unlock(f);
        ui.br_have = ui.br_idx;
        part_sample_changed(part);
        if (PV.hub) part_loop_synced(part);
        /* a hub loop's preview is its whole first bar (at the song's tempo already): heard whole, not a beat of it, so a
         * visitor judges the loop and not its first hit */
        audition_for(part, 0, PV.hub && PV.s.s.rate ? (uint32_t)((uint64_t)PV.s.s.len * 1000u / PV.s.s.rate) : 0);
        return;
    }
    for (k = 0; k < NPARTS; k++) {
        static slot_t nw;
        uint32_t f;
        if (part >= 0 && k != part) continue;
        if (slot_from(&nw, plat_data(off), size, part < 0 ? k : 0) == 0) {
            nw.src = SLOT_POOL; nw.off = off; nw.size = size; nw.demo = (uint8_t)(part < 0 ? k : 0);
        } else
            slot_demo(&nw, k & 1);
        f = plat_lock();                 /* swapped whole while the render can't read it; the engine on the new one */
        SL[k] = nw;
        if (pv_part == k) pv_part = -1;
        sd_set_sample(&E, k, &SL[k].s.s);
        plat_unlock(f);
        part_sample_changed(k);
        if (SL[k].hub) part_loop_synced(k);   /* a hub loop: at the song's tempo already, whole bars: LOOP SYNCED */
    }
    slots_save();
    if (N.dl_cap && part >= 0) {         /* too long for the room: kept, its end cut */
        char t[24];
        t_put(t_fix(t_put(t, "TO "), (float)SL[part].s.s.len / (float)SL[part].s.s.rate, 1), " S");
        app_say("KEPT, CLIPPED", t);
    } else
        app_say(part < 0 ? "KIT" : "KEPT", part < 0 ? N.kit[N.dl_kit].name : SL[part].s.name);
}

/* the browser's step, once a main-loop frame: a demo sample is taken at once. A server's: its picture asked at once
 * (drawn as soon as it comes), its preview fetched at once (a newer turn replaces it), kept after a rest of 1.5 s */
static void browse_step(void)
{
    uint32_t now = plat_ms();
    int k;
    if (!ui.br_wait) return;
    k = br_net(ui.br_idx);
    if (k < 0) {                         /* the demo's: no fetch */
        if (now - ui.br_at < 60u) return;   /* (not on every detent of a quick turn) */
        if (ui.br_have != ui.br_idx) {   /* heard at once, through the preview slot: the part's own sample stays its own */
            uint32_t f = plat_lock();    /* (a browse that passes a demo on the way to a hub loop loses nothing) */
            slot_demo(&PV, ui.br_idx);
            pv_part = ui.br_part;
            sd_set_sample(&E, ui.br_part, &PV.s.s);
            plat_unlock(f);
            ui.br_have = ui.br_idx;
            part_sample_changed(ui.br_part);
            audition(ui.br_part, 0);
        }
        if (now - ui.br_at < 1500u) return;   /* rested on it: taken, like a hub loop's keep (no flash write per detent) */
        {
            uint32_t f = plat_lock();
            if (pv_part == ui.br_part) pv_part = -1;
            slot_demo(&SL[ui.br_part], ui.br_idx);
            sd_set_sample(&E, ui.br_part, &SL[ui.br_part].s.s);
            plat_unlock(f);
        }
        ui.br_have = -1;
        slots_save();
        ui.br_wait = 0;
        return;
    }
    if (ui.br_ov != ui.br_idx || (!overview_of(k) && now - ui.br_ov_at > 400u)) {   /* its picture (again if lost) */
        net_ask_overview(k);
        ui.br_ov = ui.br_idx;
        ui.br_ov_at = now;
    }
    if (ui.br_have != ui.br_idx) {       /* its preview, unless it is the one on its way */
        int busy = N.state == NS_ERASE || N.state == NS_FETCH || N.state == NS_VERIFY || N.state == NS_CLIP;
        if (busy && N.dl_preview && N.dl_kit == k) return;
        if (N.state == NS_FAILED && N.dl_preview && N.dl_kit == k) ui.br_have = ui.br_idx;   /* (none: on to the keep) */
        else {
            int p;
            for (p = 0; p < NPARTS; p++)     /* the buffer is rewritten: only once no part plays the old preview */
                if (E.in[p].s == &PV.s.s) { if (pv_part == p) { pv_part = -1; ev_push(EV_SAMPLE, p, 0, 0, 0, 0); } return; }
            if (busy) N.state = NS_READY;    /* the newest wish */
            if (N.kit[k].psize >= KIT_HEADER && N.kit[k].psize <= PREVIEW_MAX && net_fetch(k, ui.br_part, 1) == 0) return;
            ui.br_have = ui.br_idx;
        }
    }
    if (now - ui.br_at >= 1500u && N.state != NS_ERASE && N.state != NS_FETCH && N.state != NS_VERIFY && N.state != NS_CLIP) {
        if (net_fetch(k, ui.br_part, 0) == 0) app_say("KEEPING", N.kit[k].name);
        else app_say("CAN'T KEEP", "NO ROOM");
        ui.br_wait = 0;
    }
}

/* ------------------------------------------------------------ specials --- */
/* HOME's ALGO: how the part's sample plays (-2 loop synced, -1 loop, 0 none, 1 at its hits, 2..16 even slices) */
static int plays_as(void)
{
    if (PP.slices >= 2) return PP.marked ? 1 : PP.slices;
    if (PP.loop == SD_LOOP_FWD) return PART.sync ? -2 : -1;
    return 0;
}
static void special_text(int id, char *t)
{
    step_t *st = ui.held_white >= 0 ? &T.step[cur_part][ui.seq_page * 16 + ui.held_white] : 0;
    if (mel_text(id, t)) return;
    switch (id) {
    case SP_SLICES: {
        int v = plays_as();
        if (v == -2) t_put(t, "LOOP SYNCED");
        else if (v == -1) t_put(t, "LOOP");
        else if (v == 0) t_put(t, "WHOLE, ONCE");
        else if (v == 1) t_put(t_int(t, PP.slices), " AT HITS");
        else t_put(t_int(t, PP.slices), " EVEN SLICES");
        break;
    }
    case SP_SAMPLE:
        if (ui.br_wait || pv_part == cur_part) t_put(t, br_name(ui.br_idx));
        else t_put(t, SMP(cur_part)->name);
        break;
    case SP_DECAY: if (PP.decay <= 0.0f) t_put(t, "FULL"); else { float v = PP.decay; if (v < 1.0f) t_put(t_int(t, (int32_t)(v * 1000.0f + 0.5f)), " MS"); else t_put(t_fix(t, v, 2), " S"); } break;
    case SP_ROTATE: t_put(t, "< >"); break;
    case SP_FILL: t_put(t, SLOT(cur_part)->bpm > 20.0f ? "> AS PLAYED" : "> EVENLY"); break;
    case SP_KIT: {
        int k = kit_net(ui.kit_sel);
        t_put(t, k >= 0 ? N.kit[k].name : N.server_ip ? "LOOPS: HOME" : "NO HUB");
        break;
    }
    case SP_THEME: t_put(t, THEME_NAME[P.theme % 5u]); break;
    case SP_STEP_SLICE: if (!st || st->slice == SEQ_OFF) t_put(t, "OFF"); else if (st->slice >= SD_MAX_SLICES) t_put(t, "ALL"); else t_int(t, st->slice + 1); break;
    case SP_STEP_VEL: if (st) t_int(t, st->vel); break;
    case SP_STEP_PITCH: if (st) { if (st->pitch > 0) *t++ = '+'; t = t_int(t, st->pitch); t_put(t, " ST"); } break;
    case SP_STEP_RATCHET: if (st) { t = t_int(t, st->ratchet); t_put(t, "X"); } break;
    case SP_STEP_CHANCE: if (st) { t = t_int(t, st->chance); t_put(t, "%"); } break;
    default: t[0] = 0;
    }
}

static void special_turn(int id, int d)
{
    step_t *st = ui.held_white >= 0 ? &T.step[cur_part][ui.seq_page * 16 + ui.held_white] : 0;
    char t[48];
    if (mel_turn(id, d)) return;
    switch (id) {
    case SP_SLICES: {                    /* LOOP SYNCED, LOOP, WHOLE ONCE, AT HITS (the sample's cuts), 2..16 even */
        const kit_sample_t *s = SMP(cur_part);
        int has = s->nslices >= 2, v = plays_as(), i;
        v += d > 0 ? 1 : -1;
        if (v == 1 && !has) v += d > 0 ? 1 : -1;
        v = v < -2 ? -2 : v > SD_MAX_SLICES ? SD_MAX_SLICES : v;
        PP.loop = v < 0 ? SD_LOOP_FWD : SD_LOOP_OFF;
        PART.sync = v == -2;
        PART.play = v < 0 ? PLAY_GATE : PLAY_ONESHOT;   /* a loop plays while its key is held (a step: until the next) */
        PP.voices = v < 0 ? 1 : 2;
        if (v <= 0) { PP.slices = 0; PP.marked = 0; }
        else if (v == 1) { PP.slices = s->nslices; PP.marked = 1; for (i = 0; i < SD_MAX_SLICES; i++) PP.mark[i] = s->mark[i]; }
        else { PP.slices = v; PP.marked = 0; }
        if (cur_slice >= nslices()) cur_slice = nslices() - 1;
        ui.pick_slice = sliced() ? cur_slice : SD_MAX_SLICES;
        special_text(SP_SLICES, t);
        app_say("PLAYS AS", t);
        if (v == -2 && SLOT(cur_part)->bpm <= 20.0f) app_say("LOOP SYNCED", "THE SAMPLE HAS NO TEMPO");
        ui.vis = 1;
        break;
    }
    case SP_SAMPLE: {                    /* the library, an entry a detent */
        int n = br_count();
        if (!ui.br_wait && pv_part != cur_part) {   /* a browse starts from the part's own sample (its entry, by name) */
            br_saved = P.part[cur_part];     /* (and how it plays: given back if the browse ends without a new one) */
            br_saved_part = cur_part;
            if (SL[cur_part].src == SLOT_DEMO) ui.br_idx = SL[cur_part].demo;
            else {
                int e;
                for (e = BR_DEMO; e < n; e++)
                    if (same_name(br_name(e), SL[cur_part].kit)) { ui.br_idx = e; break; }
            }
        }
        ui.br_idx += d;
        ui.br_idx = ui.br_idx < 0 ? 0 : ui.br_idx >= n ? n - 1 : ui.br_idx;
        ui.br_part = cur_part;
        ui.br_at = plat_ms();
        ui.br_wait = 1;
        if (pv_part == cur_part && ui.br_have != ui.br_idx) {   /* moved off the preview: the kept sample */
            pv_part = -1;
            ui.br_have = -1;
            br_restore(cur_part);
            ev_push(EV_SAMPLE, cur_part, 0, 0, 0, 0);
        }
        br_info(t, ui.br_idx, n);
        app_say(br_name(ui.br_idx), t);
        ui.vis = 1;
        return;
    }
    case SP_DECAY: {                     /* FULL, then 4 s down to 20 ms: a little more each step the longer it is */
        float v = PP.decay;
        if (v <= 0.0f) v = d < 0 ? 4.0f : 0.0f;
        else {
            v *= d > 0 ? 1.12f : 0.89f;
            if (v > 4.0f) v = 0.0f;
            else if (v < 0.02f) v = 0.02f;
        }
        PP.decay = v;
        special_text(SP_DECAY, t);
        app_say("DECAY", t);
        break;
    }
    case SP_ROTATE: {
        int len = PART.seq_len, i;
        step_t tmp;
        if (d > 0) { tmp = T.step[cur_part][len - 1]; for (i = len - 1; i > 0; i--) T.step[cur_part][i] = T.step[cur_part][i - 1]; T.step[cur_part][0] = tmp; }
        else { tmp = T.step[cur_part][0]; for (i = 0; i < len - 1; i++) T.step[cur_part][i] = T.step[cur_part][i + 1]; T.step[cur_part][len - 1] = tmp; }
        app_say("ROTATE", d > 0 ? ">" : "<");
        ui.vis = 1;
        break;
    }
    case SP_FILL:
        if (d > 0) { seq_fill(cur_part); app_say("FILLED", "AS PLAYED"); }
        else { seq_clear(cur_part); app_say("TRACK", "CLEARED"); }
        ui.vis = 1;
        break;
    case SP_KIT: {
        int n = kit_count();
        ui.kit_sel = ui.kit_sel + d < 0 ? 0 : ui.kit_sel + d >= n ? (n ? n - 1 : 0) : ui.kit_sel + d;
        if (n) app_say(N.kit[kit_net(ui.kit_sel)].name, "SAVE LOADS IT");
        ui.vis = 1;
        return;
    }
    case SP_THEME: P.theme = (uint8_t)((P.theme + d + 50) % 5); break;
    case SP_STEP_SLICE: if (st) { int v = st->slice + d; v = v < SEQ_OFF ? SEQ_OFF : v > nslices() ? nslices() : v; st->slice = (int8_t)(v >= nslices() && nslices() > 1 ? SD_MAX_SLICES : v); } break;
    case SP_STEP_VEL: if (st) { int v = st->vel + 4 * d; st->vel = (uint8_t)(v < 1 ? 1 : v > 127 ? 127 : v); } break;
    case SP_STEP_PITCH: if (st) { int v = st->pitch + d; st->pitch = (int8_t)(v < -24 ? -24 : v > 24 ? 24 : v); } break;
    case SP_STEP_RATCHET: if (st) { int v = st->ratchet + d; st->ratchet = (uint8_t)(v < 1 ? 1 : v > 4 ? 4 : v); } break;
    case SP_STEP_CHANCE: if (st) { int v = st->chance + 5 * d; st->chance = (uint8_t)(v < 5 ? 5 : v > 100 ? 100 : v); } break;
    default: return;
    }
    dirty = 1;
}

/* control i turned d detents (faster turns go further) */
static void ctl_turn(int i, int d)
{
    const ctl_t *c = ctl_of(i);
    char t[48];
    int locked;
    float v;
    if (c->kind == KD_NONE || (c->kind == KD_SPECIAL && c->off == SP_NONE))
        return;
    ui.last_ctl = i;
    ui.ctl_at = plat_ms();
    if (ui.held_white >= 0)
        ui.held_edited = 1;
    if (c->kind == KD_SPECIAL) {
        special_turn(c->off, d);
        ui.redraw = 1;
        return;
    }
    v = ctl_get(c, &locked);
    if (d > 2 || d < -2)                 /* a quick turn: bigger steps */
        d *= 3;
    ctl_set(c, v + (float)d * c->step);
    v = ctl_get(c, &locked);
    val_text(c, v, t);
    if (lock_slice(c) >= 0) {            /* "S3 LEVEL": slice 3's own */
        char n[32], *q = t_put(n, "S");
        q = t_int(q, lock_slice(c) + 1);
        t_put(t_put(q, " "), c->name);
        app_say(n, t);
    } else
        app_say(c->name, t);
    if (ui.page == PG_FX) ui.vis = 1;
    ui.redraw = 1;
}

/* ------------------------------------------------------------- input --- */
static const uint8_t WHITE[16] = PLAT_WHITE_KEYS, BLACK[11] = PLAT_BLACK_KEYS;
static int white_index(uint32_t k) { int i; for (i = 0; i < 16; i++) if (WHITE[i] == k) return i; return -1; }
static int black_index(uint32_t k) { int i; for (i = 0; i < 11; i++) if (BLACK[i] == k) return i; return -1; }
/* black keys 5..11: the performance keys (app.c PF_*) */
static const uint8_t PF_OF_BLACK[11] = {0, 0, 0, 0, PF_ROLL8, PF_ROLL16, PF_ROLL32, PF_REVERSE, PF_HALF, PF_TAPESTOP, PF_DELAY};

static void midi_note_out(int note, int vel)
{
    if (note < 0 || note > 127) return;
    if (vel) plat_midi_send(0x09u | 0x90u << 8 | (uint32_t)note << 16 | (uint32_t)vel << 24, TO_USB | TO_BLE);
    else plat_midi_send(0x08u | 0x80u << 8 | (uint32_t)note << 16, TO_USB | TO_BLE);
}

/* a key recorded into the running sequencer: the step it is nearest to */
static void rec_key(int slice, int vel)
{
    int len = PART.seq_len < 1 ? 1 : PART.seq_len, s = track_step(cur_part);
    step_t *st;
    if (!SQ.running || s < 0) return;
    if (SQ.frames_to_next < step_frames(SQ.count) / 2u) s = (s + 1) % len;   /* past half the step: the next one */
    st = &T.step[cur_part][s];
    st->slice = (int8_t)slice;
    st->vel = (uint8_t)vel;
    st->ratchet = 1;
    st->chance = 100;
    st->pitch = 0;
    dirty = 1;
}

static void choose_part(int p)          /* a part picked (a black key): the pages follow it; it is heard */
{
    char t[8];
    if (p == cur_part) { audition(p, cur_slice); return; }
    cur_part = p;
    cur_slice = 0;
    ui.pick_slice = sliced() ? 0 : SD_MAX_SLICES;
    ui.held_white = -1;
    ui.br_wait = 0;
    audition(p, 0);
    t_int(t_put(t, "PART "), p + 1);
    app_say(t, SMP(p)->name);
    ui.full = 1;
}

/* a white key played as a pad: the part's slice (or the sample at the key's pitch); what is played is the pick */
static void pad_down(uint32_t k, int w, int vel)
{
    int gate = PART.play == PLAY_GATE;
    if (!sliced()) {                     /* a sample without slices (whole, or a loop): across the keys */
        int note = 53 + (int)k + 12 * ui.octave;
        ev_push(EV_HIT, cur_part, 0, vel, note - (int)SMP(cur_part)->root, (int)k + 1);
        midi_note_out(note, vel);
        ui.pick_slice = SD_MAX_SLICES;
        if (SQ.rec) rec_key(0, vel);
        return;
    }
    {
        int s = slice_of_key(w);
        if (s < 0) return;
        cur_slice = s;
        ui.pick_slice = s;
        ev_push(EV_HIT, cur_part, s, vel, 0, gate ? (int)k + 1 : 0);
        midi_note_out(36 + s, vel);
        if (SQ.rec) rec_key(s, vel);
        if (ui.page == PG_HOME) ui.vis = 1;
    }
}

/* (the screen's places and colours: below, and in melui.c and link.c) */
#define HEAD_H 24
#define VIS_Y 24
#define VIS_H 104
#define CTX_Y 128
#define CTL_Y 144
#define KEYS_Y 228
/* The Brick's look (its src/draw.c), the same on every instrument of ours: cards on black, greys and white; red is what is in
 * hand, held or sounding, and nothing else; amber is the 808. No choice of colours: they mean something. */
#define GREY(v) RGB(v, v, v)
#define C_CARD GREY(32)
#define C_GO RGB(255, 36, 26)
#define C_808 RGB(255, 176, 72)
#define C_SAW RGB(255, 132, 104)
static const uint16_t PCOL[4] = {GREY(232), C_808, GREY(200), C_SAW};
static void look(void) { pal[0] = GREY(48); pal[1] = GREY(112); pal[2] = GREY(160); pal[3] = GREY(200); pal[4] = GREY(248); }
static void card(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c) { cv_rect(x + 1, y, w - 2, 1, c); cv_rect(x, y + 1, w, h - 2, c); cv_rect(x + 1, y + h - 1, w - 2, 1, c); }
static void draw_say(void)               /* what just changed: a red dot, the words */
{
    int32_t x;
    card(4, 5, 6, 6, C_GO);
    x = cv_text(15, 1, &FONT_XS, ui.msg[0], C_HI);
    cv_text(x + 8, 1, &FONT_XS, ui.msg[1], C_GRAY);
}
static uint16_t shade(uint16_t c, uint32_t k8)   /* c at k8/8 of its brightness */
{
    uint32_t r = (c >> 11) * k8 / 8u, g = ((c >> 5) & 63u) * k8 / 8u, b = (c & 31u) * k8 / 8u;
    return (uint16_t)(r << 11 | g << 5 | b);
}
static struct {
    int16_t ph[SD_VOICES];               /* the playheads' columns drawn (-1 none) */
    int16_t step_drawn[NPARTS];          /* SEQ: each track's step drawn as playing */
    uint8_t vis;                         /* the picture must be drawn whole */
    uint32_t meter_at;
    float meter[NPARTS];
} D;
#include "melui.c"
#include "link.c"

static void key_down(uint32_t k, int vel)
{
    int w = white_index(k), b = black_index(k);
    if (link_on()) { link_key(k, vel < 1 ? 1 : vel); return; }
    if (ui.page == PG_MEL) {
        if (w >= 0) { mel_key_down(k, w, vel); return; }
        if (b < NPARTS) { ui.page = PG_HOME; ui.full = 1; }   /* a part: back to it */
    }
    if (b >= 0) {
        if (b < NPARTS) choose_part(b);
        else {
            if (!(pf_held & 0x7FFu)) pf_part = cur_part;   /* the keys act on the part played when the first went down */
            pf_held |= 1u << PF_OF_BLACK[b];
            app_say(PF_NAME[PF_OF_BLACK[b]], "");
        }
        return;
    }
    if (ui.page == PG_SEQ && !sel_held()) {                /* a step: the pick placed (or taken away) */
        step_t *st = &T.step[cur_part][ui.seq_page * 16 + w];
        int pick = sliced() ? (ui.pick_slice >= SD_MAX_SLICES ? SD_MAX_SLICES : ui.pick_slice) : 0;
        ui.held_white = w;
        ui.held_edited = 0;
        ui.held_was_on = st->slice == pick;
        if (!ui.held_was_on) {
            st->slice = (int8_t)pick;
            st->vel = (uint8_t)vel;
            st->ratchet = 1;
            st->chance = 100;
            st->pitch = 0;
            dirty = 1;
            audition(cur_part, pick);
        }
        ui.vis = 1;
        return;
    }
    ui.held_white = w;
    ui.held_edited = 0;
    pad_down(k, w, vel);
}

static void key_up(uint32_t k)
{
    int w = white_index(k), b = black_index(k);
    if (MK.v1[k]) { mel_key_up(k); if (!link_on()) return; }
    if (link_on()) { link_key(k, 0); return; }
    if (b >= 0) {
        if (b >= NPARTS) pf_held &= ~(1u << PF_OF_BLACK[b]);
        return;
    }
    if (ui.page == PG_SEQ && ui.held_white == w && !sel_held()) {
        if (ui.held_was_on && !ui.held_edited) { T.step[cur_part][ui.seq_page * 16 + w].slice = SEQ_OFF; dirty = 1; ui.vis = 1; }
        ui.held_white = -1;
        return;
    }
    if (ui.held_white == w) ui.held_white = -1;
    if (!sliced()) { ev_push(EV_RELEASE, cur_part, 0, 0, 0, (int)k + 1); midi_note_out(53 + (int)k + 12 * ui.octave, 0); }
    else if (slice_of_key(w) >= 0) {
        if (PART.play == PLAY_GATE) ev_push(EV_RELEASE, cur_part, 0, 0, 0, (int)k + 1);
        midi_note_out(36 + slice_of_key(w), 0);
    }
}

static void tap_tempo(void)
{
    uint32_t now = plat_ms(), i, n = 0, sum = 0;
    if (ui.taps && now - ui.tap_at[(ui.taps - 1u) & 3u] > 2000u) ui.taps = 0;   /* a pause: a new count */
    ui.tap_at[ui.taps++ & 3u] = now;
    for (i = 1; i < ui.taps && i < 4u; i++) { sum += ui.tap_at[(ui.taps - i) & 3u] - ui.tap_at[(ui.taps - i - 1u) & 3u]; n++; }
    if (n && sum) {
        float bpm = 60000.0f * (float)n / (float)sum;
        char t[12];
        if (bpm >= 40.0f && bpm <= 250.0f) { P.bpm10 = (uint16_t)(bpm * 10.0f + 0.5f); dirty = 1; }
        t_fix(t, (float)P.bpm10 * 0.1f, 1);
        app_say("TAP", t);
    } else
        app_say("TAP", "AGAIN");
}

static void button_down(uint32_t b)
{
    static const int8_t PAGE_OF[NB] = {[B_HOME] = PG_HOME + 1, [B_FX] = PG_FX + 1, [B_SEQ] = PG_SEQ + 1, [B_GLO] = PG_GLO + 1};
    if (link_on()) { link_button(b); return; }
    if (b == B_ARP) {                    /* the melody; again: the other voice */
        if (ui.page == PG_MEL) MK.voice ^= 1u;
        ui.page = PG_MEL; ui.held_white = -1; ui.full = 1;
        app_say(MEL_NAME[MK.voice], "ARP: THE OTHER ONE");
        return;
    }
    if (PAGE_OF[b]) {
        int pg = PAGE_OF[b] - 1;
        if (pg == PG_HOME && ui.held_white >= 0 && ui.page != PG_SEQ && sliced()) {   /* held slice + HOME: its own values gone */
            int s = slice_of_key(ui.held_white), j;
            if (s >= 0) {
                uint32_t f = plat_lock();
                for (j = E.in[cur_part].nlock[s] - 1; j >= 0; j--) sd_lock_clear(&E.in[cur_part], s, E.in[cur_part].lock[s][j].off);
                plat_unlock(f);
                ui.held_edited = 1;
                dirty = 1;
                app_say("SLICE", "BACK TO THE PART'S");
                return;
            }
        }
        ui.page = pg;
        ui.full = 1;
        app_say(PAGE_NAME[pg], "");
        return;
    }
    switch (b) {
    case B_OCTDN: case B_OCTUP: {
        int d = b == B_OCTUP ? 1 : -1;
        if (ui.page == PG_SEQ) {
            int pages = (PART.seq_len + 15) / 16, pg = ui.seq_page + d;
            ui.seq_page = pg < 0 ? 0 : pg >= pages ? pages - 1 : pg;
            { char t[12]; t_int(t_put(t, "STEPS "), ui.seq_page * 16 + 1); app_say("PAGE", t); }
            ui.vis = 1;
        } else {
            ui.octave = ui.octave + d < -3 ? -3 : ui.octave + d > 3 ? 3 : ui.octave + d;
            { char t[8]; t[0] = ui.octave < 0 ? '-' : '+'; t_int(t + 1, ui.octave < 0 ? -ui.octave : ui.octave); app_say("OCTAVE", t); }
        }
        break;
    }
    case B_PLAY:
        if (SQ.running) { SQ.want_stop = 1; app_say("STOP", ""); }
        else { SQ.want_start = 1; app_say("PLAY", ""); }
        break;
    case B_REC:
        SQ.rec = !SQ.rec;
        app_say("RECORD", SQ.rec ? "ON: PLAY THE KEYS" : "OFF");
        break;
    case B_SAVE:
        if (ui.page == PG_GLO && kit_net(ui.kit_sel) >= 0) {   /* GLOBAL: the kit into the four parts */
            if (net_fetch(kit_net(ui.kit_sel), -1, 0) == 0) app_say("LOADING", N.kit[kit_net(ui.kit_sel)].name);
            else app_say("NETWORK", "BUSY");
            break;
        }
        app_say(project_save() == 0 ? "SAVED" : "SAVE FAILED", "");
        break;
    case B_EDIT:                         /* the part muted / back */
        if (ui.page == PG_MEL) { M.mute[MK.voice] ^= 1u; dirty = 1; ui.vis = 1; app_say(M.mute[MK.voice] ? "MUTED" : "UNMUTED", MEL_NAME[MK.voice]); break; }
        PART.mute = (uint8_t)!PART.mute;
        dirty = 1;
        app_say(PART.mute ? "MUTED" : "UNMUTED", "");
        break;
    case B_LFO:
        tap_tempo();
        break;
    case B_ENV:                          /* the song: the melody's patterns in a row (linked: the Brick's) */
        M.song ^= 1u; dirty = 1; ui.vis = 1;
        app_say(M.song ? "SONG" : "PATTERN", M.song ? "ALL PATTERNS IN A ROW" : "THIS ONE GOES ROUND");
        break;
    case B_SEL:                          /* on MELODY: undo, as PRESET back; never the clearing. On GLOBAL: the Brick, without a cable */
        if (ui.page == PG_GLO) { lkair_ask(); ui.vis = 1; break; }
        if (ui.page == PG_MEL) { if (mu_has) { mel_back(MK.voice); app_say("UNDO", ""); } else app_say("UNDO", "NOTHING TO UNDO"); ui.vis = 1; }
        break;
    }
    ui.redraw = 1;
}

static void input(void)
{
    uint32_t keys, btn = plat_buttons(), k, down;
    int32_t e;
    touch_poll();
    keys = touch_keys();
    down = btn & ~ui.btn;
    ui.btn = btn;                        /* (SEL held: on SEQ the keys are pads, read in key_down) */
    if ((down >> B_SEL & 1u) && ui.page == PG_SEQ) ui.redraw = 1;
    for (k = 0; k < NB; k++)
        if (down >> k & 1u) button_down(k);
    for (k = 0; k < NKEYS; k++) {
        uint32_t bit = 1u << k;
        if ((keys & bit) && !(ui.keys & bit)) key_down(k, touch_vel(k));
        else if (!(keys & bit) && (ui.keys & bit)) key_up(k);
    }
    if (link_on()) {
        for (k = 0; k < NE; k++) if ((e = plat_enc((int)k)) != 0) link_turn((int)k, e);
        if (keys != ui.keys || down) ui.redraw = 1;
        ui.keys = keys;
        return;
    }
    if ((e = plat_enc(EN_SELECT)) != 0) {    /* SELECT: the slice (heard); on SEQ the page; a held step: its chance */
        if (ui.page == PG_SEQ && ui.held_white >= 0)
            ctl_turn(1, e);
        else if (ui.page == PG_SEQ) {
            int pages = (PART.seq_len + 15) / 16, pg = ui.seq_page + (e > 0 ? 1 : -1);
            ui.seq_page = pg < 0 ? 0 : pg >= pages ? pages - 1 : pg;
            ui.vis = 1;
        } else if (ui.page == PG_GLO) {
            ;                            /* (nothing: the look is the Brick's) */
        } else if (ui.page == PG_MEL) {
            { int k = mel_ask(e); say_pattern(k, mel_next >= 0); ui.vis = 1; }
        } else {
            int n = nslices(), s = cur_slice + e;
            cur_slice = s < 0 ? 0 : s >= n ? n - 1 : s;
            ui.pick_slice = sliced() ? cur_slice : SD_MAX_SLICES;
            audition(cur_part, cur_slice);
            ui.vis = 1;
        }
        ui.redraw = 1;
    }
    if ((e = plat_enc(EN_ALGO)) != 0) ctl_turn(0, e);
    if ((e = plat_enc(EN_PRESET)) != 0) ctl_turn(1, e);
    if ((e = plat_enc(EN_K1)) != 0) ctl_turn(2, e);
    if ((e = plat_enc(EN_K2)) != 0) ctl_turn(3, e);
    if ((e = plat_enc(EN_K3)) != 0) ctl_turn(4, e);
    if ((e = plat_enc(EN_K4)) != 0) ctl_turn(5, e);
    if (keys != ui.keys || down) ui.redraw = 1;
    ui.keys = keys;
}
void app_input_only(void) { input(); }

/* ------------------------------------------------------------- the screen --- */
/* 240 x 240, top to bottom:
 *   0..23    the header: the four parts as tabs (each its colour and a live meter), the page, the tempo and where
 *            the bar is (or STOP / REC)
 *   24..127  the page's picture: the waveform and its slices (HOME), the colour and the echoes and the tail (FX),
 *            the four tracks (SEQ), the kits, the parts' samples and the network (GLOBAL)
 *   128..143 the context: the pick and the sample (or its preview), or for a moment what just changed
 *   144..227 the six controls, each with its value's place in its range; the one turned last large; a slice's own
 *            value marked
 *   228..239 the keys: slices in the part's colour, the parts and the performance keys, what is held
 * What moves is drawn alone: a playhead redraws its own columns of the waveform, a step its own cell. */

#define PC (PCOL[cur_part & 3])


/* ---- the header ---- */
static void draw_header(void)
{
    char t[24];
    int k;
    cv_begin(240, HEAD_H, C_BLACK);
    for (k = 0; k < NPARTS; k++) {       /* the tabs: number, colour, the part's level now */
        int32_t x = 2 + k * 22;
        uint16_t c = PCOL[k];
        char n[2] = {(char)('1' + k), 0};
        int on = k == cur_part;
        float m = D.meter[k];
        card(x, 1, 20, 17, on ? C_GO : C_LINE);
        cv_text(x + 7, 2, &FONT_B, n, on ? C_BLACK : (P.part[k].mute ? C_DIM : c));
        if (P.part[k].mute) cv_rect(x + 2, 9, 16, 1, on ? C_BLACK : C_GO);
        cv_rect(x, 20, (int32_t)(m * 20.0f), 3, C_GO);
    }
    cv_text(94, 4, &FONT_B, PAGE_NAME[ui.page], C_HI);
    if (SQ.running) {                    /* where the bar is: bar.beat */
        uint32_t steps_per_beat = 2u << P.div, beat = SQ.count / steps_per_beat;
        char *q = t_int(t, (int32_t)(beat / 4u % 100u + 1u));
        *q++ = '.';
        t_int(q, (int32_t)(beat % 4u + 1u));
        cv_text(236 - text_w(&FONT_B, t), 4, &FONT_B, t, C_GO);
    } else {
        const char *st = SQ.rec ? "REC" : "STOP";
        cv_text(236 - text_w(&FONT_XS, st), 6, &FONT_XS, st, SQ.rec ? C_GO : C_DIM);
    }
    t_fix(t, seq_bpm(), 0);
    cv_text(196 - text_w(&FONT_T, t), 8, &FONT_T, t, C_GRAY);
    cv_blit(0, 0);
}

/* ---- the waveform (HOME) ---- */
static int slice_at(float f)            /* the slice a place in the sample lies in */
{
    int n = nslices(), k;
    float lo, hi;
    for (k = 0; k < n; k++) {
        sd_slice_region(&PP, k, &lo, &hi);
        if (f >= lo && f < hi) return k;
    }
    return -1;
}

/* columns x0 .. x0+w-1 of the waveform's picture: the whole sample, its slices as bands, the selected one lit */
static void draw_wave_cols(int x0, int w)
{
    const kit_sample_t *s = SMP(cur_part);
    int x, n = nslices(), mid, top = 4, h = VIS_H - top - 4, v, loop = !sliced() && PP.loop == SD_LOOP_FWD;
    uint16_t band0 = shade(PC, 7), band1 = shade(PC, 5);      /* the slices as cards, the one in hand red, the wave cut out of them */
    mid = top + h / 2;
    cv_begin((uint32_t)w, VIS_H, C_BLACK);
    for (x = x0; x < x0 + w; x++) {
        int lx = x - x0, mn, mx, k, ci;
        float f = ((float)x + 0.5f) / 240.0f;
        k = n > 1 ? slice_at(f) : 0;
        cv_rect(lx, top, 1, h, n < 2 ? C_CARD : k == cur_slice ? C_GO : (k & 1) ? band1 : band0);
        ci = x * KIT_OVERVIEW / 240;
        mn = s->ov[2 * ci] * (h / 2 - 1) / 128;
        mx = s->ov[2 * ci + 1] * (h / 2 - 1) / 128;
        if (mx < mn + 1) mx = mn + 1;
        cv_rect(lx, mid - mx, 1, mx - mn, n > 1 ? GREY(16) : PC);
        if (loop && (x == 0 || x == 239)) cv_rect(lx, top, 1, h, C_GO);   /* a loop: its two ends marked */
    }
    for (v = 1; v < n; v++) {            /* the cuts and the slices' numbers */
        float lo, hi;
        int cx;
        sd_slice_region(&PP, v, &lo, &hi);
        cx = (int)(lo * 240.0f);
        if (cx >= x0 - 1 && cx < x0 + w + 1)
            cv_rect(cx - x0, top, 2, h, C_BLACK);
    }
    for (v = 0; v < n && n > 1; v++) {
        char t[4];
        float lo, hi;
        int cx;
        sd_slice_region(&PP, v, &lo, &hi);
        cx = (int)((lo + hi) * 0.5f * 240.0f);
        if (cx < x0 - 12 || cx > x0 + w + 12) continue;
        t_int(t, v + 1);
        cv_text(cx - x0 - text_w(&FONT_T, t) / 2, top + 1, &FONT_T, t, C_BLACK);
    }
    if (loop && x0 < 80) cv_text(6 - x0, top + 1, &FONT_T, PART.sync ? "LOOP SYNCED" : "LOOP", C_HI);
    {
        sd_instance *in = &E.in[cur_part];
        int vv;
        for (vv = 0; vv < SD_VOICES; vv++) {
            int px = D.ph[vv];
            if (px >= x0 && px < x0 + w && in->v[vv].active)
                cv_rect(px - x0, top, 1, h, n > 1 ? C_WHITE : C_GO);
        }
    }
    cv_blit((uint32_t)x0, VIS_Y);
}

/* the playheads moved: their old and new columns redrawn, nothing else */
static void playheads(int whole)
{
    sd_instance *in = &E.in[cur_part];
    int v;
    for (v = 0; v < SD_VOICES; v++) {
        int nx = -1, ox = D.ph[v];
        if (in->v[v].active && !in->v[v].fade_out && in->s) {
            float f = (float)(uint32_t)(in->v[v].pos >> 32) / (float)in->s->len;
            nx = (int)(f * 240.0f);
            if (nx < 0 || nx >= 240) nx = -1;
        }
        if (nx == ox) continue;
        D.ph[v] = (int16_t)nx;
        if (whole) continue;
        if (ox >= 0) draw_wave_cols(ox, 1);
        if (nx >= 0) draw_wave_cols(nx, 1);
    }
}

/* ---- FX: the colour (a sine through it), the echoes of a hit, the reverb's tail ---- */
static void draw_fx(void)
{
    int x, k, h = 44, mid = 4 + h / 2, py = -1;
    char t[32];
    cv_begin(240, VIS_H, C_BLACK);
    cv_rect(4, mid, 232, 1, C_LINE);
    for (x = 0; x < 232; x++) {          /* the colour */
        float ph = (float)x / 232.0f, in = fm_sinf(ph * 6.2831853f * 2.0f), y = in, a = P.colour_amt;
        if (P.colour == COLOUR_DRIVE) { float u = in * fm_exp2f(a * 5.3f); y = u / fm_sqrtf(1.0f + u * u); }
        else if (P.colour == COLOUR_FOLD) y = fm_sinf((in * (1.0f + a * 7.0f)) * 1.5707963f);
        else if (P.colour == COLOUR_CRUSH) {
            float step = fm_exp2f(1.0f - (16.0f - 12.0f * a)), span = 232.0f * (1.0f - a * 0.57f);
            float hold = (float)(int)(ph * span), hin = fm_sinf(hold / span * 6.2831853f * 2.0f);
            y = (float)(int)(hin / step + (hin < 0 ? -0.5f : 0.5f)) * step;
        }
        {
            int yy = mid - (int)(y * (float)(h / 2 - 2)), yi = mid - (int)(in * (float)(h / 2 - 2));
            cv_pset(4 + x, yi, C_DIM);
            if (py >= 0) cv_line(3 + x, py, 4 + x, yy, P.colour ? C_GO : C_GRAY);
            py = yy;
        }
    }
    {                                    /* the echoes (4 s) over the reverb's tail: this part's sends */
        int top = 54, hh = VIS_H - top - 2;
        float ms = DSYNC_BEATS[P.delay_sync % NDSYNC] * 60000.0f / seq_bpm(), g = PP.send_dly, fb = P.bus.delay_fb;
        float rt = 0.6f * fm_exp2f(P.bus.rv_size * 4.74f);
        cv_rect(4, top + hh, 232, 1, C_LINE);
        for (x = 0; x < 232; x++) {
            float tt = (float)x * 4.0f / 232.0f, e = PP.send_rv * fm_exp2f(-tt / rt * 9.97f);
            int32_t eh = (int32_t)(e * (float)hh);
            if (eh > 0) cv_rect(4 + x, top + hh - eh, 1, eh, shade(C_GRAY, 4));
        }
        for (k = 1; k < 24 && g > 0.01f; k++, g *= fb) {
            int32_t xx = 4 + (int32_t)((float)k * ms / 4000.0f * 232.0f);
            if (xx > 236) break;
            cv_rect(xx, top + hh - (int32_t)(g * (float)hh), 3, (int32_t)(g * (float)hh), PC);
        }
        t_put(t_put(t_int(t, (int32_t)ms), " MS  "), DSYNC_NAME[P.delay_sync % NDSYNC]);
        cv_text(234 - text_w(&FONT_T, t), top - 2, &FONT_T, t, C_GRAY);
        cv_text(6, top - 2, &FONT_T, COLOUR_NAME[P.colour % COLOUR_N], P.colour ? C_GO : C_DIM);
    }
    cv_blit(0, VIS_Y);
}

/* ---- SEQ: the four tracks, this page of 16 steps; each track its own playhead (its own length) ---- */
#define SEQ_ROW_H 24
static void draw_seq_cell(int part, int i)   /* one step of one track */
{
    int s = ui.seq_page * 16 + i, len = P.part[part].seq_len;
    const step_t *st = &T.step[part][s];
    int32_t x = 4 + i * 14 + (i / 4) * 2, y = VIS_Y + 2 + part * (SEQ_ROW_H + 1), w = 12, h = SEQ_ROW_H - 2;
    uint16_t c = PCOL[part];
    int playing = SQ.running && s == track_step(part), held = part == cur_part && ui.held_white == i;
    cv_begin((uint32_t)w + 2, (uint32_t)h + 2, C_BLACK);
    if (s >= len) cv_rect(1, h / 2, w, 2, C_LINE);
    else if (st->slice == SEQ_OFF) { card(1, 1, w, h, part == cur_part ? C_LINE : C_CARD); if (i % 4 == 0) cv_rect(w / 2, h / 2, 2, 2, C_DIM); }
    else {
        int32_t vh = 4 + (h - 4) * st->vel / 127;
        uint16_t cc = st->chance < 100u ? shade(c, 4) : c;
        if (playing) cc = C_GO;          /* it sounds */
        card(1, 1, w, h, shade(c, 2));
        cv_rect(1, 1 + h - vh, w, vh, cc);
        if (st->ratchet > 1u) { int r; for (r = 0; r < st->ratchet; r++) cv_rect(2 + r * 3, 2, 2, 2, C_BLACK); }
        if (part == cur_part && st->slice == ui.pick_slice) cv_rect(w / 2, h - 3, 2, 2, C_BLACK);   /* the pick's steps */
    }
    if (playing) cv_rect(1, h, w, 2, C_GO);
    if (held) { cv_rect(0, 0, w + 2, 2, C_GO); cv_rect(0, h, w + 2, 2, C_GO); cv_rect(0, 0, 2, h + 2, C_GO); cv_rect(w, 0, 2, h + 2, C_GO); }
    cv_blit((uint32_t)x - 1u, (uint32_t)y - 1u);
}
static void draw_seq(void)
{
    int p, i;
    cv_begin(240, VIS_H, C_BLACK);
    for (p = 0; p < NPARTS; p++)
        if (p == cur_part) cv_rect(0, 1 + p * (SEQ_ROW_H + 1), 3, SEQ_ROW_H, C_GO);
    cv_blit(0, VIS_Y);
    for (p = 0; p < NPARTS; p++) {
        for (i = 0; i < 16; i++) draw_seq_cell(p, i);
        D.step_drawn[p] = (int16_t)(SQ.running ? track_step(p) : -1);
    }
}
static void seq_steps_moved(void)       /* only the cells whose playhead came or went */
{
    int p;
    for (p = 0; p < NPARTS; p++) {
        int now = SQ.running ? track_step(p) : -1, was = D.step_drawn[p];
        if (now == was) continue;
        if (was >= 0 && was / 16 == ui.seq_page) draw_seq_cell(p, was % 16);
        if (now >= 0 && now / 16 == ui.seq_page) draw_seq_cell(p, now % 16);
        D.step_drawn[p] = (int16_t)now;
    }
}

/* ---- GLOBAL: the server's kits, the parts' samples, the network, the load ---- */
static void draw_glo(void)
{
    int i, n = kit_count(), first = ui.kit_sel - 2, rows = 4;
    char t[48];
    cv_begin(240, VIS_H, C_BLACK);
    if (first > n - rows) first = n - rows;
    if (first < 0) first = 0;
    if (!n) cv_text(8, 2, &FONT_XS, N.server_ip ? "HUB LOOPS ARE ON HOME: PRESET" : "NO LOOP HUB YET", C_DIM);
    for (i = 0; i < rows && first + i < n; i++) {
        int e = first + i, k = kit_net(e), y = 2 + i * 13, sel = e == ui.kit_sel;
        if (sel) card(2, y - 1, 236, 13, C_GO);
        cv_text(8, y, &FONT_XS, N.kit[k].name, sel ? C_BLACK : C_HI);
        t_put(t_int(t_put(t_int(t, N.kit[k].nsamples), " SAMPLES  "), (int32_t)(N.kit[k].size / 1024u)), " KB");
        cv_text(232 - text_w(&FONT_T, t), y + 2, &FONT_T, t, sel ? C_BLACK : C_DIM);
    }
    {                                    /* the four parts' samples */
        int k, y = 56;
        for (k = 0; k < NPARTS; k++) {
            cv_rect(4, y + k * 9 + 2, 5, 5, PCOL[k]);
            cv_text(12, y + k * 9 - 1, &FONT_T, SMP(k)->name, k == cur_part ? C_WHITE : C_GRAY);
        }
    }
    if (N.state == NS_ERASE || N.state == NS_FETCH || N.state == NS_VERIFY) {   /* a load */
        uint32_t pct = N.dl_size ? N.written * 100u / N.dl_size : 0;
        if (pct > 100u) pct = 100u;
        cv_rect(120, 58, 114, 6, C_LINE);
        cv_rect(120, 58, (int32_t)(114u * pct / 100u), 6, C_GO);
    }
    {
        char *q = t;
        if (N.server_ip) { q = t_put(q, N.server_name); q = t_put(q, ": "); q = t_int(q, br_count() - BR_DEMO); t_put(q, br_count() - BR_DEMO == 1 ? " LOOP" : " LOOPS"); }
        else { q = t_put(q, "WIFI "); t_put(q, N.state == NS_WAIT_WIFI ? "NOT JOINED" : wifi_name()); }
        cv_text(120, 68, &FONT_T, t, N.state == NS_FAILED ? C_GO : C_GRAY);
        if (N.state == NS_FAILED) cv_text(120, 79, &FONT_T, N.why, C_GO);
        else cv_text(120, 79, &FONT_T, A.want ? "LOOKING FOR THE BRICK" : "SEL: PLAY THE BRICK", A.want ? C_GO : C_HI);
    }
    {
        uint32_t peak = render_us_max * 100u / (APP_BLOCK * 1000000u / SD_RATE);
        char *q = t_put(t, "CPU ");
        q = t_int(q, (int32_t)plat_cpu_pct());
        q = t_put(q, "%  PEAK ");
        q = t_int(q, (int32_t)peak);
        q = t_put(q, "%  LATE ");
        q = t_int(q, (int32_t)plat_xruns());
        t_put(q, two_cores && plat_cpu2_on() ? "  2 CORES" : "  1 CORE");
        cv_text(6, VIS_H - 12, &FONT_T, t, plat_xruns() ? C_GO : C_DIM);
    }
    cv_blit(0, VIS_Y);
}

/* HOME while browsing, before the preview plays: the entry's picture (as soon as the server sent it) and its name */
static int browsing_shown(void)
{
    return ui.page == PG_HOME && ui.br_wait && ui.br_part == cur_part && pv_part != cur_part && br_net(ui.br_idx) >= 0;
}
static void draw_browse(void)
{
    const int8_t *ov = overview_of(br_net(ui.br_idx));
    int x, top = 4, h = VIS_H - 8, mid = top + h / 2;
    cv_begin(240, VIS_H, C_BLACK);
    if (ov)
        for (x = 0; x < 240; x++) {
            int mn = ov[2 * x] * (h / 2 - 1) / 128, mx = ov[2 * x + 1] * (h / 2 - 1) / 128;
            if (mx < mn + 1) mx = mn + 1;
            cv_rect(x, mid - mx, 1, mx - mn, shade(PC, 5));
        }
    cv_text(6, top + 1, &FONT_T, ov ? "LOADING" : "...", C_WHITE);
    cv_blit(0, VIS_Y);
}

static void draw_vis(void)
{
    int v;
    switch (ui.page) {
    case PG_HOME: if (browsing_shown()) { draw_browse(); break; } playheads(1); draw_wave_cols(0, 240); break;
    case PG_FX: draw_fx(); break;
    case PG_SEQ: draw_seq(); break;
    case PG_MEL: draw_mel(); break;
    default: draw_glo(); break;
    }
    if (ui.page != PG_HOME)
        for (v = 0; v < SD_VOICES; v++) D.ph[v] = -1;
}

/* ---- the context line: the pick and the sample, or what just changed ---- */
static void draw_ctx(void)
{
    char t[64], *q;
    cv_begin(240, 16, C_BLACK);
    if (plat_ms() < ui.msg_until) {
        draw_say();
    } else if (ui.page == PG_SEQ && ui.held_white >= 0 && !sel_held()) {
        const step_t *st = &T.step[cur_part][ui.seq_page * 16 + ui.held_white];
        q = t_put(t, "STEP ");
        q = t_int(q, ui.seq_page * 16 + ui.held_white + 1);
        q = t_put(q, st->slice == SEQ_OFF ? "  OFF" : "  SLICE ");
        if (st->slice != SEQ_OFF) { if (st->slice >= SD_MAX_SLICES) t_put(q, "ALL"); else t_int(q, st->slice + 1); }
        cv_text(6, 1, &FONT_XS, t, C_WHITE);
    } else {
        int busy = N.state == NS_ERASE || N.state == NS_FETCH || N.state == NS_VERIFY;
        q = t_put(t, ui.page == PG_SEQ && sel_held() ? "PADS: PICK " : "PICK ");   /* what a tap on SEQ places */
        if (!sliced() || ui.pick_slice >= SD_MAX_SLICES) t_put(q, "WHOLE");
        else { q = t_put(q, "SLICE "); t_int(q, ui.pick_slice + 1); }
        if (ui.page == PG_MEL) t_put(t_put(t, MEL_NAME[MK.voice]), SQ.rec ? ": REC WRITES IT" : ": NO WRONG NOTES");
        cv_text(6, 1, &FONT_XS, t, ui.page == PG_MEL ? MEL_COL[MK.voice] : C_HI);
        if (pf_held) {
            int b;
            for (b = 0; b < PF_N; b++) if (pf_held >> b & 1u) break;
            cv_text(234 - text_w(&FONT_XS, PF_NAME[b]), 1, &FONT_XS, PF_NAME[b], C_GO);
        } else {
            q = t_put(t, pv_part == cur_part ? "PREVIEW " : busy && N.dl_part == cur_part ? "LOADING " : "");
            t_put(q, pv_part == cur_part ? br_name(ui.br_idx) : SMP(cur_part)->name);
            cv_text(234 - text_w(&FONT_XS, t), 1, &FONT_XS, t, pv_part == cur_part ? C_GO : C_GRAY);
        }
    }
    cv_blit(0, CTX_Y);
}

/* ---- the six controls ---- */
static float ctl_frac(const ctl_t *c, float v) { return c->hi > c->lo ? (v - c->lo) / (c->hi - c->lo) : 0; }
static void draw_controls(void)
{
    int i;
    uint32_t now = plat_ms();
    cv_begin(240, 84, C_BLACK);
    for (i = 0; i < 6; i++) {
        const ctl_t *c = ctl_of(i);
        int32_t x = i < 2 ? 2 + i * 119 : 2 + (i - 2) * 59, y = i < 2 ? 0 : 30, w = i < 2 ? 117 : 57, hh = i < 2 ? 28 : 54;
        int lit = ui.last_ctl == i && now - ui.ctl_at < 900u, locked = 0, special = c->kind == KD_SPECIAL;
        float v = 0, fr = -1;
        char t[48];
        if (!c->name[0]) continue;
        t[0] = 0;
        if (special) special_text(c->off, t);
        else { v = ctl_get(c, &locked); val_text(c, v, t); fr = ctl_frac(c, v); }
        if (special && c->off == SP_DECAY) fr = PP.decay <= 0.0f ? 1.0f : PP.decay / 4.0f;
        card(x, y, w, hh - 1, lit ? C_GO : C_CARD);
        cv_text(x + 4, y + 1, &FONT_T, c->name, lit ? C_BLACK : C_GRAY);
        if (locked) cv_rect(x + w - 7, y + 4, 4, 4, lit ? C_BLACK : C_GO);
        if (i >= 2) {                    /* K1..K4: the value, large while turned, and its place in the range */
            const felucca_font_t *f = lit && text_w(&FONT_M, t) <= w - 4 ? &FONT_M : text_w(&FONT_S, t) <= w - 4 ? &FONT_S : &FONT_T;
            cv_text(x + 4, y + (f == &FONT_M ? 14 : 18), f, t, lit ? C_BLACK : C_HI);
            if (fr >= 0) {
                if (fr > 1) fr = 1;
                cv_rect(x + 4, y + hh - 8, w - 8, 3, lit ? shade(C_GO, 4) : GREY(64));
                if (c->lo < 0 && c->hi > 0) {     /* a signed value: from the middle */
                    int32_t m = x + 4 + (w - 8) / 2, e = x + 4 + (int32_t)(fr * (float)(w - 8));
                    cv_rect(e < m ? e : m, y + hh - 8, (e < m ? m - e : e - m) + 1, 3, lit ? C_BLACK : C_HI);
                } else
                    cv_rect(x + 4, y + hh - 8, (int32_t)(fr * (float)(w - 9)) + 1, 3, lit ? C_BLACK : C_HI);
            }
        } else {
            const felucca_font_t *f = text_w(&FONT_XS, t) <= w - 4 ? &FONT_XS : &FONT_T;
            cv_text(x + 4, y + 12, f, t, lit ? C_BLACK : C_HI);
        }
    }
    cv_blit(0, CTL_Y);
}

/* ---- the keys ---- */
static void draw_keys(void)
{
    int i;
    cv_begin(240, 12, C_BLACK);
    for (i = 0; i < 16; i++) {
        uint32_t k = WHITE[i];
        int is = sliced() && slice_of_key(i) >= 0;
        uint16_t c = ui.keys >> k & 1u ? C_GO : ui.page == PG_MEL ? shade(MEL_COL[MK.voice], i % 7 ? 3u : 7u) : is ? shade(PC, i == cur_slice ? 8u : 4u) : sliced() ? C_LINE : shade(PC, 4);
        if (ui.page == PG_SEQ && !sel_held()) {
            int s = ui.seq_page * 16 + i;
            c = ui.keys >> k & 1u ? C_GO : s == track_step(cur_part) && SQ.running ? C_GO
                : T.step[cur_part][s].slice != SEQ_OFF && s < PART.seq_len ? PC : C_LINE;
        }
        cv_rect(2 + i * 15, 5, 13, 7, c);
    }
    for (i = 0; i < 11; i++) {
        static const uint8_t AT[11] = {0, 1, 2, 4, 5, 7, 8, 9, 11, 12, 14};
        uint32_t k = BLACK[i];
        uint16_t c = ui.keys >> k & 1u || i == cur_part ? C_GO : i < NPARTS ? shade(PCOL[i], 5) : GREY(104);
        cv_rect(2 + AT[i] * 15 + 9, 0, 9, 4, c);
    }
    cv_blit(0, KEYS_Y);
}

/* the screen in words, when a screen reader asks for it (fm1-reader's WHERE; tools/fm1_remote.py screen) */
static void speak(void)
{
    static char t[ANN_MAX + 1];
    char v[48], *q;
    int i;
    if (!ann_on() || !ann_where())
        return;
    if (link_on()) {
        q = t_put(t_put(t, "ON THE BRICK, "), A.on ? "NO CABLE. " : "CABLE. ");
        q = t_put(t_put(t_put(q, LR_NAME[LU.role]), LU.seq ? " STEPS. " : ". "), link_playing() ? "PLAYING. " : "STOPPED. ");
        q = t_put(t_int(t_put(q, "PATTERN "), LS.cc[8] + 1), ". SENT ");
        q = t_put(t_int(q, A.seq), " HEARD ");
        q = t_put(t_int(q, A.ack), " TRIP ");
        q = t_put(t_int(q, A.trip), " MOST ");
        t_int(q, A.trip_max);
        ann_say(t, 0, ANN_NOW);
        return;
    }
    q = t_put(t, "PART ");
    q = t_int(q, cur_part + 1);
    q = t_put(q, ". ");
    q = t_put(q, PAGE_NAME[ui.page]);
    q = t_put(q, ". ");
    q = t_put(q, pv_part == cur_part ? "PREVIEW " : "");
    q = t_put(q, SMP(cur_part)->name);
    q = t_put(q, SQ.running ? ". PLAYING. " : ". ");
    for (i = 0; i < 6; i++) {
        const ctl_t *c = ctl_of(i);
        int locked;
        if (!c->name[0]) continue;
        v[0] = 0;
        if (c->kind == KD_SPECIAL) special_text(c->off, v); else val_text(c, ctl_get(c, &locked), v);
        if (q - t + 4 + (long)sizeof v > (long)ANN_MAX) break;
        q = t_put(q, c->name);
        q = t_put(q, " ");
        q = t_put(q, v);
        q = t_put(q, ". ");
    }
    if (ui.page == PG_GLO && q - t < (long)ANN_MAX - 70) {
        q = t_put(q, "CPU ");
        q = t_int(q, (int32_t)plat_cpu_pct());
        q = t_put(q, " PEAK ");
        q = t_int(q, (int32_t)(render_us_max * 100u / (APP_BLOCK * 1000000u / SD_RATE)));
        q = t_put(q, " LATE ");
        q = t_int(q, (int32_t)plat_xruns());
        q = t_put(q, two_cores && plat_cpu2_on() ? " CORES 2" : " CORES 1");
        q = t_put(q, ". WIFI ");
        q = t_put(q, N.state == NS_WAIT_WIFI ? "NOT JOINED" : N.server_ip ? N.server_name : wifi_name());
        q = t_put(q, ". NET ");
        q = t_put(q, NS_NAME[N.state]);
        if (N.state == NS_FETCH) { q = t_put(q, " "); q = t_int(q, (int32_t)(N.written * 100u / (N.dl_size ? N.dl_size : 1u))); q = t_put(q, "%"); }
        if (N.state == NS_FAILED) { q = t_put(q, " "); q = t_put(q, N.why); }
    }
    ann_say(t, 0, ANN_NOW);
}

static void lights(void)
{
    uint32_t b = 0, kl = 0, kd = 0, km = 0;
    static const uint8_t PG_BTN[PG_N] = {B_HOME, B_FX, B_SEQ, B_GLO, B_ARP};
    int i;
    b |= 1u << PG_BTN[ui.page];
    if (SQ.running) b |= LED_PLAY_GREEN;
    if (SQ.rec) b |= 1u << B_REC;
    if (dirty) b |= 1u << B_SAVE;
    if (ui.page == PG_MEL ? M.mute[MK.voice] : PART.mute) b |= 1u << B_EDIT;
    if (M.song) b |= 1u << B_ENV;
    for (i = 0; i < 16; i++) {
        if (ui.page == PG_MEL) {         /* the roots bright-ish, the rest dim; what sounds lit */
            int s = SQ.running ? mel_step_now() : -1;
            if (s >= 0 && !M.mute[MK.voice] && (MK.voice == MV_TUNE ? MP.tune[s] >> i & 1 : bass_row(s) == i)) kl |= 1u << WHITE[i];
            else if (i % 7 == 0) km |= 1u << WHITE[i];
            else kd |= 1u << WHITE[i];
        } else if (ui.page == PG_SEQ && !sel_held()) {
            int s = ui.seq_page * 16 + i;
            if (SQ.running && s == track_step(cur_part)) kl |= 1u << WHITE[i];
            else if (s < PART.seq_len && T.step[cur_part][s].slice != SEQ_OFF) kd |= 1u << WHITE[i];
        } else if (slice_of_key(i) >= 0 && sliced()) {
            if (i == last_played[cur_part] || i == cur_slice) kl |= 1u << WHITE[i];
            else kd |= 1u << WHITE[i];
        }
    }
    for (i = 0; i < 11; i++) {
        if (i == cur_part && ui.page != PG_MEL) kl |= 1u << BLACK[i];
        else kd |= 1u << BLACK[i];
    }
    kl |= ui.keys;
    plat_lights(b, kl, 0, kd, 1);
    plat_lights_mid(0, km);
}

#ifdef PLAT_HOST
static void ui_host_reboot(void) { memset(&ui, 0, sizeof ui); memset(&D, 0, sizeof D); }
#endif

void app_ui_init(void)
{
    int v, p;
    touch_on(1);
    look();
    lcd_fill(0, 0, 240, 240, C_BLACK);
    ui.last_ctl = -1;
    ui.held_white = -1;
    ui.br_have = -1;
    ui.br_ov = -1;
    ui.br_idx = SL[0].src == SLOT_DEMO ? SL[0].demo : 0;
    ui.pick_slice = sliced() ? 0 : SD_MAX_SLICES;
    ui.full = 1;
    for (v = 0; v < SD_VOICES; v++) D.ph[v] = -1;
    for (p = 0; p < NPARTS; p++) D.step_drawn[p] = -1;
}

void app_frame(void)
{
    static uint32_t last_hits, frame, last_beat, ctl_lit;
    uint32_t now = plat_ms(), hits = 0;
    int k, moving = 0;
    link_step();
    input();
    mel_tick();
    if (link_on()) { speak(); audition_step(); link_frame(); return; }
    speak();
    browse_step();
    audition_step();
    frame++;
    /* it saves by itself: four seconds after the last change, while nothing plays (a store write holds the sound) */
    if (dirty && !ui.was_dirty) ui.dirty_at = now;
    ui.was_dirty = dirty;
    if (dirty && !SQ.running && now - ui.dirty_at > 4000u && ui.held_white < 0 && !ui.br_wait && project_save() == 0)
        ui.redraw = 1;
    if (net_changed) {
        static uint32_t hinted_bpm;      /* a new list for the song: say so once, and where to turn (the hub is the point) */
        net_changed = 0;
        if (ui.page == PG_GLO || browsing_shown()) D.vis = 1;
        ui.redraw = 1;
        if (N.state == NS_READY && N.listed && hinted_bpm != song_bpm100() && ui.page == PG_HOME && !ui.br_wait) {
            char a[24], b[24];
            hinted_bpm = song_bpm100();
            t_put(t_int(t_put(t_int(a, br_count() - BR_DEMO), br_count() - BR_DEMO == 1 ? " LOOP AT " : " LOOPS AT "), (int32_t)((hinted_bpm + 50u) / 100u)), " BPM");
            t_put(b, "TURN SAMPLE");
            app_say(a, b);
            ui.msg_until = plat_ms() + 4000u;   /* (longer than a value: it is the way in) */
        }
    }
    if (ui.vis) { ui.vis = 0; D.vis = 1; }
    if (ui.page == PG_GLO) { static uint32_t at; if (now - at > 500u) { at = now; D.vis = 1; } }
    if (ui.full) { ui.full = 0; lcd_fill(0, 0, 240, 240, C_BLACK); ui.redraw = 1; D.vis = 1; }
    if (ui.msg_until && now >= ui.msg_until) { ui.msg_until = 0; ui.redraw = 1; }
    if (ui.last_ctl >= 0 && ctl_lit && now - ui.ctl_at >= 900u) { ctl_lit = 0; ui.redraw = 1; }
    if (ui.last_ctl >= 0 && now - ui.ctl_at < 900u) ctl_lit = 1;
    for (k = 0; k < NPARTS; k++) hits += E.hits[k];
    if (now - D.meter_at >= 33u) {       /* the meters: 30 times a second, falling back slowly */
        D.meter_at = now;
        for (k = 0; k < NPARTS; k++) {
            float m = E.in[k].peak * (1.0f / 32768.0f);
            m = m > 1.0f ? 1.0f : m;
            D.meter[k] = m > D.meter[k] ? m : D.meter[k] * 0.8f;
            if (D.meter[k] > 0.01f) moving = 1;
        }
    }
    if (SQ.running) {
        uint32_t beat = SQ.count / (2u << P.div);
        if (beat != last_beat) { last_beat = beat; moving = 1; }
    }
    if (D.vis) {
        D.vis = 0;
        draw_vis();
    } else if (ui.page == PG_HOME && !browsing_shown())
        playheads(0);
    else if (ui.page == PG_SEQ)
        seq_steps_moved();
    else if (ui.page == PG_MEL) { static int was = -2; int s = SQ.running ? mel_step_now() : -1; if (s != was || mel_next >= 0 || mel_fresh) { was = s; D.vis = 1; } }
    if (ui.redraw || hits != last_hits) {
        last_hits = hits;
        draw_ctx();
        draw_keys();
    }
    if (ui.redraw || (moving && (frame & 1u) == 0u))
        draw_header();
    if (ui.redraw) {
        ui.redraw = 0;
        draw_controls();
    }
    lights();
}
