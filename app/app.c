/* SPDX-License-Identifier: MPL-2.0 */
/* SLOPLER: a sampler and slicer for the FM-1 on fm1-base. The sound is sdcore's engine (Sample Drum's, shared):
 * four parts, each a sample of the kit read in place from the flash, sliced at the kit's cuts, with Fraction-style
 * slice rules and drive / fold / crush, mixed to stereo with a delay and a reverb they share (the send bus). This
 * file: the state, the audio (render, sequencer, MIDI, LFO, performance keys) and the project; ui.c: the pages and
 * the screen; kit.c: kits; net.c: kits over the network. Part of the unity build (device/unity.c), after the
 * platform: gfx.c and announce.c are in scope. */
#include <stddef.h>
#include "engine.h"
#include "fastmath.h"
#ifndef PLAT_HOST
/* the engine is in RAM (sd_config.h SD_HOT): the app's code in the flash calls it through a pointer, as plat.h's
 * PLAT_FAR says (a direct call does not reach) */
#define sd_init PLAT_FAR(sd_init)
#define sd_defaults PLAT_FAR(sd_defaults)
#define sd_sanitize PLAT_FAR(sd_sanitize)
#define sd_set_sample PLAT_FAR(sd_set_sample)
#define sd_trigger_slice PLAT_FAR(sd_trigger_slice)
#define sd_set_tag PLAT_FAR(sd_set_tag)
#define sd_release_tag PLAT_FAR(sd_release_tag)
#define sd_lock_set PLAT_FAR(sd_lock_set)
#define sd_lock_get PLAT_FAR(sd_lock_get)
#define sd_lock_clear PLAT_FAR(sd_lock_clear)
#define sd_slice_region PLAT_FAR(sd_slice_region)
#define sd_attach_memory PLAT_FAR(sd_attach_memory)
#define sd_render PLAT_FAR(sd_render)
#define sd_ima_decode PLAT_FAR(sd_ima_decode)
#define sd_mix_clear PLAT_FAR(sd_mix_clear)
#define sd_render_parts PLAT_FAR(sd_render_parts)
#define sd_bus_mix PLAT_FAR(sd_bus_mix)
#endif

#include "kit.c"

/* ------------------------------------------------------------------ state --- */
#define NPARTS SD_INSTANCES
#define SEQ_MAX 64
#define SEQ_OFF (-1)
typedef struct {
    int8_t slice;                        /* SEQ_OFF, 0..15, or SD_MAX_SLICES: the whole sample */
    uint8_t vel;                         /* 1..127 */
    int8_t pitch;                        /* semitones -24..24 */
    uint8_t ratchet;                     /* hits in the step: 1..4 */
    uint8_t chance;                      /* 1..100 % */
    uint8_t rsv[3];
} step_t;

enum { KEYS_SLICE, KEYS_CHROMA };
enum { PLAY_ONESHOT, PLAY_GATE };
enum { CLK_INT, CLK_MIDI };
enum { LFO_SINE, LFO_TRI, LFO_SAW, LFO_SQUARE, LFO_RANDOM, LFO_NSHAPE };

typedef struct {
    sd_params p;                         /* the part's sound */
    uint8_t rsv0;                        /* (was the kit's sample: each part has its own now, kit.c's slots) */
    uint8_t keys, play, mute;            /* KEYS_*, PLAY_*, muted */
    uint8_t seq_len;                     /* its track's steps, 1..64 (each part its own: polymeter) */
    uint8_t sync, rsv[2];                /* sync: its loop at the tempo (LOOP SYNCED: forward, sped to it) */
} part_t;

#define PROJ_MAGIC 0x504C5333u          /* "SLP3": a kit of four parts */
#define PROJ_VERSION 3u
#define PROJ_LOCKS 128
typedef struct {
    uint32_t magic, version;
    part_t part[NPARTS];
    sd_params bus;                       /* the shared delay and reverb: delay_ms, delay_fb, delay_tone, rv_* */
    float master;
    /* the slice locks, packed: part, slice, parameter (offset in sd_params), value */
    uint16_t nlocks;
    struct { uint8_t part, slice; uint16_t off; uint32_t bits; } lock[PROJ_LOCKS];
    uint16_t bpm10;                      /* 400 .. 2500 */
    uint8_t swing, div;                  /* 0..75 %; 0 1/8, 1 1/16, 2 1/32 */
    uint8_t rsv1, midi_ch, clock, theme; /* 0 omni or 1..16 (parts on it and the three after); CLK_* */
    uint8_t lfo_shape, lfo_sync, lfo_target, lfo_div, lfo_part;   /* lfo_part: 0..3 a part, 4 all */
    uint8_t delay_sync, rsv[2];          /* the delay's time as a division of the beat (0: in ms) */
    float lfo_rate, lfo_depth;           /* Hz (or a division with sync); 0..1 */
    /* the kit's: one for all four parts */
    float kit_pitch, kit_fine;           /* semitones -24..24; cents -100..100 */
    uint8_t colour, rsv2[3];             /* COLOUR_*: drive, fold or crush on every part */
    float colour_amt;                    /* 0..1 */
} project_t;
enum { COLOUR_OFF, COLOUR_DRIVE, COLOUR_FOLD, COLOUR_CRUSH, COLOUR_N };

#define PATT_MAGIC 0x50415431u          /* "PAT1" */
typedef struct {
    uint32_t magic;
    step_t step[NPARTS][SEQ_MAX];
} pattern_t;

static project_t P;                      /* what SAVE keeps */
static pattern_t T;                      /* the tracks (saved with it, an object of their own) */
static sd_engine E PLAT_POOL;            /* (34 KB: the pool, not the static RAM) */
/* what each part plays: its slot (kit.c), or for the part being browsed a preview in RAM (net.c) */
static slot_t SL[NPARTS];
static slot_t PV;                        /* the preview */
static volatile int pv_part = -1;        /* the part it stands in for (-1: none) */
#define SLOT(p) (pv_part == (p) ? &PV : &SL[p])
#define SMP(p) (&SLOT(p)->s)
static uint8_t dirty;

/* the part the panel plays and edits, its slice the UI talks about (EDIT, locks), what each part played last */
static volatile int cur_part, cur_slice;
static volatile int last_played[NPARTS] = {-1, -1, -1, -1};
#define PP (P.part[cur_part].p)          /* the current part's sound */
#define PART (P.part[cur_part])

/* --------------------------------------------------------- events to audio --- */
/* the main loop asks, the audio interrupt does: the engine is the render's alone */
enum { EV_HIT, EV_RELEASE, EV_PANIC, EV_SAMPLE, EV_TUNE, EV_BASS, EV_SLIDE, EV_LET };   /* from EV_TUNE: mel.c's */
typedef struct { uint8_t type, part, slice, vel; int8_t semi; int8_t tag; } event_t;
#define EVQ 32u
static event_t evq[EVQ];
static volatile uint32_t ev_w, ev_r;
static void ev_push(uint8_t type, int part, int slice, int vel, int semi, int tag)
{
    uint32_t w = ev_w;
    if (w - ev_r >= EVQ)
        return;                          /* full: a hit dropped, never a hang */
    evq[w % EVQ].type = type;
    evq[w % EVQ].part = (uint8_t)part;
    evq[w % EVQ].slice = (uint8_t)slice;
    evq[w % EVQ].vel = (uint8_t)vel;
    evq[w % EVQ].semi = (int8_t)semi;
    evq[w % EVQ].tag = (int8_t)tag;
    ev_w = w + 1u;
}

/* ------------------------------------------------------------ the sequencer --- */
static struct {
    volatile uint8_t running, rec;
    volatile int step;                   /* the global step count's position (-1 stopped); a track's step: step % its length */
    uint32_t count;                      /* steps since start */
    uint32_t frames_to_next;             /* until the next step */
    struct { uint32_t left, gap; step_t s; } sub[NPARTS];   /* ratchets still to come in this step, per part */
    uint32_t pulse;                      /* MIDI clock: pulses since start (24 a quarter) */
    uint32_t last_clock_ms, clock_gap_ms[8], clock_n;
    float ext_bpm;                       /* from MIDI clock (0 none yet) */
    volatile uint8_t want_start, want_stop;
    uint32_t rnd;
} SQ;

static float seq_bpm(void)
{
    if (P.clock == CLK_MIDI && SQ.ext_bpm > 20.0f)
        return SQ.ext_bpm;
    return (float)P.bpm10 * 0.1f;
}
/* frames in one step at the tempo (1/8, 1/16 or 1/32), with swing on the odd steps */
static uint32_t step_frames(uint32_t step)
{
    float per_beat = (float)SD_RATE * 60.0f / seq_bpm();
    float f = per_beat / (float)(2 << P.div);
    float sw = (float)P.swing * 0.01f * 0.5f;            /* swing 0..75 %: the off-step comes up to 37.5 % late */
    f *= (step & 1u) ? 1.0f - sw : 1.0f + sw;
    return f < 64.0f ? 64u : (uint32_t)f;
}
static int track_step(int part) { int len = P.part[part].seq_len < 1 ? 1 : P.part[part].seq_len; return SQ.step < 0 ? -1 : (int)(SQ.count % (uint32_t)len); }
static uint32_t seq_rand(void) { SQ.rnd = SQ.rnd * 1664525u + 1013904223u; return SQ.rnd >> 8; }

static void play_hit(int part, int slice, int vel, int semi, int tag)
{
    sd_set_tag(&E, part, tag);
    sd_trigger_slice(&E, part, slice, 0, (float)vel * (1.0f / 127.0f), (float)semi);
    last_played[part] = slice;
}

static void seq_fire(int part, const step_t *s)
{
    const sd_params *p = &P.part[part].p;
    int n = p->slices >= 2 ? p->slices : 1;
    int k = s->slice >= SD_MAX_SLICES ? n : s->slice;
    if (s->slice == SEQ_OFF || P.part[part].mute || (s->slice < SD_MAX_SLICES && s->slice >= n && n > 1))
        return;
    if (s->chance < 100u && seq_rand() % 100u >= s->chance)
        return;
    play_hit(part, n > 1 ? k : 0, s->vel, s->pitch, 0);
}

#include "mel.c"
/* the next step: each track's hit, and its ratchets spread over the step */
static void seq_step(void)
{
    int p;
    SQ.count = SQ.step < 0 ? 0 : SQ.count + 1u;
    SQ.step = (int)(SQ.count % SEQ_MAX);
    SQ.frames_to_next = step_frames(SQ.count);
    mel_step();
    for (p = 0; p < NPARTS; p++) {
        const step_t *s = &T.step[p][track_step(p)];
        seq_fire(p, s);
        SQ.sub[p].left = 0;
        if (s->slice != SEQ_OFF && s->ratchet > 1u) {
            SQ.sub[p].s = *s;
            SQ.sub[p].s.chance = 100;
            SQ.sub[p].left = s->ratchet - 1u;
            SQ.sub[p].gap = SQ.frames_to_next / s->ratchet;
        }
    }
}
/* the part's track from its sample's own timing: each slice on the step where it falls at the kit's tempo (or spread
 * evenly when the kit has none); the track as long as the sample. The tempo then changes, the slices stay in place */
static void seq_fill(int part)
{
    part_t *pt = &P.part[part];
    const kit_sample_t *ks = SMP(part);
    int n = pt->p.slices >= 2 ? pt->p.slices : 1, i, len;
    float secs = (float)ks->s.len / (float)ks->s.rate, bpm = SLOT(part)->bpm > 20.0f ? SLOT(part)->bpm : seq_bpm();
    float step_s = 60.0f / bpm / (float)(2 << P.div);
    len = (int)(secs / step_s + 0.5f);
    if (len < 1) len = 1;
    if (len > SEQ_MAX) len = SEQ_MAX;
    for (i = 0; i < SEQ_MAX; i++) {
        T.step[part][i].slice = SEQ_OFF; T.step[part][i].vel = 100; T.step[part][i].pitch = 0;
        T.step[part][i].ratchet = 1; T.step[part][i].chance = 100;
    }
    for (i = 0; i < n; i++) {
        float lo, hi;
        int st;
        sd_slice_region(&pt->p, i, &lo, &hi);
        st = n > 1 ? (int)((lo - pt->p.start) * secs / step_s + 0.5f) : 0;
        if (st >= 0 && st < len && T.step[part][st].slice == SEQ_OFF) T.step[part][st].slice = (int8_t)i;
    }
    pt->seq_len = (uint8_t)len;
}
static void seq_clear(int part)
{
    int i;
    for (i = 0; i < SEQ_MAX; i++) T.step[part][i].slice = SEQ_OFF;
}

static void seq_start(void)
{
    SQ.step = -1;
    SQ.count = 0;
    SQ.frames_to_next = 0;
    SQ.pulse = 0;
    SQ.running = 1;
}
static void seq_stop(void)
{
    int p, v;
    SQ.running = 0;
    SQ.step = -1;
    for (p = 0; p < NPARTS; p++) {
        SQ.sub[p].left = 0;
        if (P.part[p].p.loop != SD_LOOP_OFF)   /* a loop the pattern started has no key to let it go: it fades */
            for (v = 0; v < SD_VOICES; v++)
                if (E.in[p].v[v].active && !E.in[p].v[v].fade_out) E.in[p].v[v].fade_out = SD_FADE;
    }
}

/* ---------------------------------------------------------- performance keys --- */
/* the black keys in SLICE play: held, they change how the current part plays (tape stop: all of them); let go,
 * it's back as it was (the render copies the panel's values in each block: nothing to restore) */
enum { PF_ROLL4, PF_ROLL8, PF_ROLL16, PF_ROLL32, PF_REVERSE, PF_HALF, PF_DOUBLE, PF_TAPESTOP, PF_CRUSH, PF_DELAY,
       PF_REVERB, PF_N };
static const char *const PF_NAME[PF_N] = {"ROLL 1/4", "ROLL 1/8", "ROLL 1/16", "ROLL 1/32", "REVERSE", "HALF SPEED",
                                          "DOUBLE SPEED", "TAPE STOP", "CRUSH", "DELAY THROW", "REVERB THROW"};
static volatile uint32_t pf_held;        /* bit PF_*: held now (the main loop writes, the render reads) */
static volatile int pf_part;             /* the part they act on (the current one when they went down) */

static void pf_apply(sd_params *p, uint32_t held, uint32_t n, int is_part)
{
    if (!is_part)
        return;
    if (held >> PF_CRUSH & 1u) { p->crush_on = 1; p->crush_bits = 5.0f; p->crush_mix = 1.0f; p->crush_rate = 0.4f; }
    if (held >> PF_DELAY & 1u) { if (p->send_dly < 0.8f) p->send_dly = 0.8f; }
    if (held >> PF_REVERB & 1u) { if (p->send_rv < 0.8f) p->send_rv = 0.8f; }
    (void)n;
}
/* The rolling buffer: the last half second of the mix, kept as it plays, for the keys that act on what is sounding
 * now, all four parts at once, in time:
 *   ROLL 1/8, 1/16, 1/32  the last 1/8 (1/16, 1/32) of a beat at the tempo repeated (a beat repeat: what was playing,
 *                         not the sample from its start), its seams faded
 *   REVERSE               the mix backwards from the moment of the press
 *   TAPE STOP             the mix slowing to a standstill over 0.6 s, as a turntable stops
 *   HALF SPEED            the mix at half speed (an octave down) from the press
 * In and out over 5 ms: no click either way. Mono: the FM-1's speaker is one (the headphones get it in the middle) */
#define CAP_N 24000u                     /* 0.54 s: 1/8 of a beat down to 56 BPM */
static int16_t cap[CAP_N] PLAT_POOL;
enum { MF_NONE, MF_ROLL, MF_REVERSE, MF_TAPE, MF_HALF };
static struct {
    uint32_t w;                          /* the next sample written (the ring's head) */
    int mode;                            /* MF_*: what plays while mix > 0 */
    uint32_t start, len, k;              /* ROLL: the segment (its start, length) and the place in it; REVERSE: its start */
    float rp, v;                         /* TAPE, HALF: the read head (ring position) and its speed */
    float mix;                           /* 0 the live mix .. 1 the effect */
    uint32_t want_len;                   /* ROLL: the length the held key asks for */
} MF;

static int mf_mode_of(uint32_t held)
{
    if (held >> PF_TAPESTOP & 1u) return MF_TAPE;
    if (held >> PF_REVERSE & 1u) return MF_REVERSE;
    if (held >> PF_HALF & 1u) return MF_HALF;
    if (held & (1u << PF_ROLL8 | 1u << PF_ROLL16 | 1u << PF_ROLL32)) return MF_ROLL;
    return MF_NONE;
}
static uint32_t mf_roll_len(uint32_t held)  /* the division held, at the tempo, in samples */
{
    float beat = (float)SD_RATE * 60.0f / seq_bpm(), f;
    f = (held >> PF_ROLL32 & 1u) ? beat / 8.0f : (held >> PF_ROLL16 & 1u) ? beat / 4.0f : beat / 2.0f;
    if (f > (float)(CAP_N - 256u)) f = (float)(CAP_N - 256u);
    return f < 64.0f ? 64u : (uint32_t)f;
}
static float cap_at(float pos)           /* the ring between two samples (pos: any position, wrapped) */
{
    float fl = (float)(int32_t)pos, fr;
    int32_t i = (int32_t)fl;
    if (pos < fl) { fl -= 1.0f; i--; }
    fr = pos - fl;
    i %= (int32_t)CAP_N;
    if (i < 0) i += (int32_t)CAP_N;
    return (float)cap[i] + ((float)cap[(uint32_t)(i + 1) % CAP_N] - (float)cap[i]) * fr;
}

/* n stereo frames of the mix, in place: captured, and the effect mixed in */
static void mf_process(int16_t *o, uint32_t n, uint32_t held)
{
    int want = mf_mode_of(held);
    uint32_t i;
    if (want != MF_NONE && (MF.mode == MF_NONE || MF.mix == 0.0f || want != MF.mode)) {   /* a press: the effect starts now */
        MF.mode = want;
        MF.k = 0;
        MF.rp = (float)MF.w;
        MF.v = want == MF_HALF ? 0.5f : 1.0f;
        if (want == MF_ROLL) {
            uint32_t phase = 0;
            MF.want_len = mf_roll_len(held);
            MF.len = MF.want_len;
            if (SQ.running && P.clock == CLK_INT && SQ.step >= 0) {   /* on the grid: the last whole division, in phase */
                uint32_t L = step_frames(SQ.count), into = L > SQ.frames_to_next ? L - SQ.frames_to_next : 0;
                uint32_t steps = (MF.len + L / 2u) / L;           /* the division in steps (1/16: 1 at 1/16 steps) */
                if (steps >= 1u) phase = (into + (SQ.count % steps) * L) % MF.len;
                else phase = into % MF.len;
            }
            MF.start = (MF.w + 2u * CAP_N - phase - MF.len) % CAP_N;
            MF.k = phase;                /* (the repeat goes on where the beat is: in time with the pattern) */
        }
        if (want == MF_REVERSE) MF.start = MF.w;
    }
    if (MF.mode == MF_ROLL && want == MF_ROLL && mf_roll_len(held) != MF.want_len) {   /* another division: from the next seam */
        MF.want_len = mf_roll_len(held);
    }
    for (i = 0; i < n; i++) {
        float live = 0.5f * ((float)o[2 * i] + (float)o[2 * i + 1]), e = 0.0f, target = want != MF_NONE ? 1.0f : 0.0f;
        int frozen = MF.mix > 0.0f && (MF.mode == MF_ROLL || MF.mode == MF_REVERSE);
        if (!frozen) { cap[MF.w] = (int16_t)live; MF.w = (MF.w + 1u) % CAP_N; }
        MF.mix += target > MF.mix ? 1.0f / 220.0f : -1.0f / 220.0f;
        if (MF.mix > 1.0f) MF.mix = 1.0f;
        if (MF.mix <= 0.0f) { MF.mix = 0.0f; if (want == MF_NONE) MF.mode = MF_NONE; }
        switch (MF.mode) {
        case MF_ROLL: {                  /* the segment again and again, 1.5 ms fades at its seams */
            float g = 1.0f;
            if (MF.k < 64u) g = (float)MF.k * (1.0f / 64.0f);
            if (MF.len - MF.k < 64u) g = (float)(MF.len - MF.k) * (1.0f / 64.0f);
            e = (float)cap[(MF.start + MF.k) % CAP_N] * g;
            if (++MF.k >= MF.len) {
                MF.k = 0;
                if (MF.want_len != MF.len) {   /* the new division from here: the latest of the segment */
                    MF.start = (MF.start + MF.len - MF.want_len + CAP_N) % CAP_N;
                    MF.len = MF.want_len;
                }
            }
            break;
        }
        case MF_REVERSE: {               /* backwards from the press, through the whole buffer, again */
            uint32_t back = MF.k % (CAP_N - 1u);
            float g = back < 64u ? (float)back * (1.0f / 64.0f) : CAP_N - 1u - back < 64u ? (float)(CAP_N - 1u - back) * (1.0f / 64.0f) : 1.0f;
            e = (float)cap[(MF.start + CAP_N - 1u - back) % CAP_N] * g;
            MF.k++;
            break;
        }
        case MF_TAPE:                    /* slower and slower, then still */
            if (MF.v > 0.0f) {
                e = cap_at(MF.rp);
                MF.rp += MF.v;
                MF.v -= 1.0f / (0.6f * (float)SD_RATE);
            } else
                MF.v = 0.0f;
            break;
        case MF_HALF:                    /* half speed: falls behind the head; a beat back again when the ring runs out */
            e = cap_at(MF.rp);
            MF.rp += 0.5f;
            if ((float)MF.w - MF.rp + (MF.rp > (float)MF.w ? (float)CAP_N : 0.0f) > (float)(CAP_N - 512u))
                MF.rp += (float)mf_roll_len(1u << PF_ROLL8) * 2.0f;
            if (MF.rp >= (float)CAP_N) MF.rp -= (float)CAP_N;
            break;
        default:
            break;
        }
        if (MF.mix > 0.0f) {
            float l = (float)o[2 * i] * (1.0f - MF.mix) + e * MF.mix, r = (float)o[2 * i + 1] * (1.0f - MF.mix) + e * MF.mix;
            o[2 * i] = (int16_t)(l > 32767.0f ? 32767.0f : l < -32768.0f ? -32768.0f : l);
            o[2 * i + 1] = (int16_t)(r > 32767.0f ? 32767.0f : r < -32768.0f ? -32768.0f : r);
        }
    }
}

/* ------------------------------------------------------------------- LFO --- */
/* into the engine's assignable modulation (its CV 2) of one part or all: a target and an amount */
static struct { float ph, held, last; uint32_t rnd; } LF = {0, 0.5f, 0, 1};
static const uint8_t LFO_TARGETS[] = {SD_CV2_NONE, SD_CV2_PITCH, SD_CV2_START, SD_CV2_END, SD_CV2_LEVEL, SD_CV2_DECAY,
                                      SD_CV2_CHANCE, SD_CV2_VARY, SD_CV2_RPT};
static const char *const LFO_TARGET_NAME[] = {"OFF", "PITCH", "START", "END", "LEVEL", "DECAY", "CHANCE", "VARY", "REPEATS"};
#define NLFO_TARGETS (sizeof LFO_TARGETS / sizeof LFO_TARGETS[0])
static const char *const LFO_SHAPE_NAME[LFO_NSHAPE] = {"SINE", "TRIANGLE", "SAW", "SQUARE", "RANDOM"};
static const char *const LFO_DIV_NAME[] = {"FREE", "4 BARS", "2 BARS", "1 BAR", "1/2", "1/4", "1/8", "1/16"};
static const float LFO_DIV_BEATS[] = {0, 16.0f, 8.0f, 4.0f, 2.0f, 1.0f, 0.5f, 0.25f};   /* 0: FREE, the rate in Hz */
static const char *const LFO_PART_NAME[] = {"PART 1", "PART 2", "PART 3", "PART 4", "ALL"};

static void lfo_block(uint32_t n)
{
    float hz, v;
    int k;
    if (P.lfo_target == 0 || P.lfo_target >= NLFO_TARGETS || P.lfo_depth <= 0.0f) {
        for (k = 0; k < NPARTS; k++) E.in[k].cv2 = -1.0f;
        return;
    }
    hz = P.lfo_div && P.lfo_div < 8u ? seq_bpm() / 60.0f / LFO_DIV_BEATS[P.lfo_div] : P.lfo_rate;
    LF.ph += hz * (float)n * (1.0f / (float)SD_RATE);
    if (LF.ph >= 1.0f) {
        LF.ph -= (float)(int)LF.ph;
        LF.rnd = LF.rnd * 1664525u + 1013904223u;
        LF.held = (float)(LF.rnd >> 8) * (1.0f / 16777216.0f);
    }
    switch (P.lfo_shape) {
    case LFO_TRI: v = LF.ph < 0.5f ? 2.0f * LF.ph : 2.0f - 2.0f * LF.ph; break;
    case LFO_SAW: v = 1.0f - LF.ph; break;
    case LFO_SQUARE: v = LF.ph < 0.5f ? 1.0f : 0.0f; break;
    case LFO_RANDOM: v = LF.held; break;
    default: v = 0.5f + 0.5f * fm_sinf(LF.ph * 6.2831853f); break;
    }
    LF.last = v;
    for (k = 0; k < NPARTS; k++) {
        sd_instance *in = &E.in[k];
        if (P.lfo_part < NPARTS && P.lfo_part != k) { in->cv2 = -1.0f; continue; }
        in->p.cv2_target = LFO_TARGETS[P.lfo_target];
        in->p.cv2_amount = P.lfo_depth;
        in->cv2 = v;
    }
}

/* --------------------------------------------------------------- MIDI in --- */
static void note_to_play(int part, uint32_t note, uint32_t vel, int on);
static uint32_t midi_clock_out;          /* clock ticks sent (the tick sends them) */

static void midi_clock_in(void)
{
    uint32_t now = plat_ms(), gap = now - SQ.last_clock_ms;
    SQ.last_clock_ms = now;
    if (gap > 0u && gap < 200u) {
        uint32_t i, sum = 0;
        SQ.clock_gap_ms[SQ.clock_n++ % 8u] = gap;
        if (SQ.clock_n >= 8u) {
            for (i = 0; i < 8u; i++)
                sum += SQ.clock_gap_ms[i];
            SQ.ext_bpm = 60000.0f * 8.0f / (24.0f * (float)sum);
        }
    }
    if (P.clock == CLK_MIDI && SQ.running) {
        uint32_t per_step = 24u >> (1u + P.div);        /* clocks a step: 6 at 1/16 */
        if (per_step < 1u)
            per_step = 1u;
        if (SQ.pulse % per_step == 0u) {
            seq_step();
            SQ.frames_to_next = 0xFFFFFFFFu;               /* the clock places the steps, not the frame count */
        }
        SQ.pulse++;
    }
}

static int link_wanted(uint32_t st, uint32_t d1, uint32_t d2);   /* link.c */
/* the part a channel message is for: OMNI, the current part; else the channel set and the three after it */
static int midi_part(uint32_t st)
{
    int ch = (int)(st & 15u) + 1, base = P.midi_ch;
    if (base == 0) return cur_part;
    if (ch < base || ch >= base + NPARTS) return -1;
    return ch - base;
}

static void midi_in(void)
{
    uint32_t pkt;
    int port;
    while (plat_midi_in(&pkt, &port)) {
        uint32_t st = (pkt >> 8) & 0xFFu, d1 = (pkt >> 16) & 0x7Fu, d2 = pkt >> 24 & 0x7Fu;
        int part;
        if (port == PORT_USB && link_wanted(st, d1, d2)) continue;   /* SLOPLER on the Brick */
        if (st == 0xF8u) { midi_clock_in(); continue; }
        if (st == 0xFAu || st == 0xFBu) { if (P.clock == CLK_MIDI) { seq_start(); SQ.frames_to_next = 0xFFFFFFFFu; } continue; }
        if (st == 0xFCu) { if (P.clock == CLK_MIDI) seq_stop(); continue; }
        if (st >= 0xF0u || (part = midi_part(st)) < 0)
            continue;
        if ((st & 0xF0u) == 0x90u && d2)
            note_to_play(part, d1, d2, 1);
        else if ((st & 0xF0u) == 0x80u || (st & 0xF0u) == 0x90u)
            note_to_play(part, d1, 0, 0);
    }
}

/* a note: in SLICE play C2 (36) and up are the slices; in CHROMATIC play the sample at that pitch */
static void note_to_play(int part, uint32_t note, uint32_t vel, int on)
{
    part_t *pt = &P.part[part];
    int tag = (int)(note & 0x7Fu) + 1;
    if (!on) {
        if (pt->play == PLAY_GATE || pt->keys == KEYS_CHROMA)
            sd_release_tag(&E, part, tag);
        return;
    }
    if (pt->keys == KEYS_SLICE) {
        int n = pt->p.slices >= 2 ? pt->p.slices : 1;
        int k = (int)note - 36;
        if (k < 0 || k > n)
            return;
        play_hit(part, n > 1 ? k : 0, (int)vel, 0, pt->play == PLAY_GATE ? tag : 0);
    } else {
        int root = SMP(part)->root;
        play_hit(part, part == cur_part ? cur_slice : 0, (int)vel, (int)note - root, tag);
    }
}

/* --------------------------------------------------------------- the render --- */
static int16_t out16[2 * 256];
static float gain_now;
static volatile uint32_t render_us_max;

/* the second core's share: parts 3 and 4 into their own mix (it reads only what the render set before handing it
 * over: the parts' settings, copied in at the block's start) */
static sd_mix mix2 PLAT_POOL;
static uint8_t two_cores;
__attribute__((section(".c1_text"))) static void parts_job(uint32_t n)
{
    sd_mix_clear(&mix2, (int)n);
    sd_render_parts(&E, 2, 2, (int)n, &mix2);
}
static uint32_t cpu2_jobs, cpu2_self;    /* jobs it took; the ones done here instead */

static void mf_process(int16_t *o, uint32_t n, uint32_t held);
static void render_part(int32_t *lr, uint32_t n, float gain)
{
    uint32_t i;
    int on2 = two_cores && plat_cpu2_on() && plat_cpu2_run(PLAT_FAR(parts_job), n);
    sd_mix_clear(&E.mix, (int)n);
    sd_render_parts(&E, 0, on2 ? 2 : NPARTS, (int)n, &E.mix);
    if (on2) {
        if (plat_cpu2_wait() != 0) { PLAT_FAR(parts_job)(n); cpu2_self++; }   /* given up (cpu2_fallback): here */
        else cpu2_jobs++;
        mel_mix(&E.mix, n);
        sd_bus_mix(&E, out16, (int)n, &mix2);
    } else {
        mel_mix(&E.mix, n);
        sd_bus_mix(&E, out16, (int)n, 0);
    }
    mf_process(out16, n, pf_held);       /* the rolling buffer: the mix captured, the held keys' effect in */
    for (i = 0; i < n; i++) {
        gain_now += (gain - gain_now) * 0.004f;
        lr[2 * i] = (int32_t)((float)out16[2 * i] * gain_now);
        lr[2 * i + 1] = (int32_t)((float)out16[2 * i + 1] * gain_now);
    }
}

/* the delay's time from the tempo, when synced: 1/16 .. 1/2, dotted and triplet */
static const char *const DSYNC_NAME[] = {"MS", "1/16", "1/16.", "1/8T", "1/8", "1/8.", "1/4T", "1/4", "1/4.", "1/2"};
static const float DSYNC_BEATS[] = {0, 0.25f, 0.375f, 0.3333333f, 0.5f, 0.75f, 0.6666667f, 1.0f, 1.5f, 2.0f};
#define NDSYNC (sizeof DSYNC_BEATS / sizeof DSYNC_BEATS[0])

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    float gain = (float)master_q12 * (1.0f / 4096.0f) * 256.0f;   /* int16 full scale to the 24-bit output */
    uint32_t done = 0, t0 = plat_ticks24(), held = pf_held;
    int k;
    if (n > 256u)
        n = 256u;
    midi_in();
    while (ev_r != ev_w) {               /* the keys' hits and releases */
        event_t *e = &evq[ev_r % EVQ];
        k = e->part % NPARTS;
        if (e->type == EV_HIT)
            play_hit(k, e->slice, e->vel, e->semi, e->tag);
        else if (e->type == EV_RELEASE)
            sd_release_tag(&E, k, e->tag);
        else if (e->type == EV_TUNE) tune_on(e->semi, (float)e->vel * (1.0f / 127.0f), 0xFFFFFFFFu, e->tag, 0);
        else if (e->type == EV_BASS || e->type == EV_SLIDE) bass_on(e->semi, 0.4f + 0.6f * (float)e->vel * (1.0f / 127.0f), 0xFFFFFFFFu, e->tag, 0, e->type == EV_SLIDE);
        else if (e->type == EV_LET) mel_let(e->part, e->tag);
        else if (e->type == EV_PANIC) {
            int p, v;
            mel_quiet = 1;
            for (p = 0; p < NPARTS; p++) {
                for (v = 0; v < SD_VOICES; v++) E.in[p].v[v].active = 0;
                E.in[p].roll_on = 0;
                E.in[p].whole = 0;
            }
        } else if (e->type == EV_SAMPLE)
            sd_set_sample(&E, k, &SMP(k)->s);
        ev_r++;
    }
    if (SQ.want_start) { SQ.want_start = 0; seq_start(); if (P.clock == CLK_MIDI) SQ.frames_to_next = 0xFFFFFFFFu; }
    if (SQ.want_stop) { SQ.want_stop = 0; seq_stop(); }
    /* the panel's values, then what the held keys and the LFO make of them */
    for (k = 0; k < NPARTS; k++) {
        sd_params *ep = &E.in[k].p;
        E.in[k].p = P.part[k].p;
        if (P.part[k].mute) ep->level = 0.0f;
        ep->pitch += P.kit_pitch;        /* the kit's pitch and tuning, and its colour, on every part */
        ep->fine = P.kit_fine;
        ep->drive_on = P.colour == COLOUR_DRIVE; ep->drive = P.colour_amt; ep->drive_mix = 1.0f; ep->drive_tone = 0.5f;
        ep->fold_on = P.colour == COLOUR_FOLD; ep->fold = P.colour_amt; ep->fold_mix = 1.0f;
        ep->crush_on = P.colour == COLOUR_CRUSH; ep->crush_bits = 16.0f - 12.0f * P.colour_amt;
        ep->crush_rate = 0.6f * P.colour_amt; ep->crush_mix = 1.0f;
        if (P.part[k].sync) {            /* a loop at the tempo: forward, sped up or slowed down to it */
            E.in[k].p.loop = SD_LOOP_FWD;
            if (SLOT(k)->bpm > 20.0f) E.in[k].p.pitch += 12.0f * fm_log2f(seq_bpm() / SLOT(k)->bpm);
        }
        pf_apply(&E.in[k].p, held, n, k == pf_part);
    }
    E.bus_p.delay_ms = P.delay_sync && P.delay_sync < NDSYNC
        ? DSYNC_BEATS[P.delay_sync] * 60000.0f / seq_bpm() : P.bus.delay_ms;
    if (E.bus_p.delay_ms > (float)SD_DELAY_MAX * 1000.0f / (float)SD_RATE - 5.0f)
        E.bus_p.delay_ms = (float)SD_DELAY_MAX * 1000.0f / (float)SD_RATE - 5.0f;
    E.bus_p.delay_fb = P.bus.delay_fb;
    E.bus_p.delay_tone = P.bus.delay_tone;
    E.bus_p.rv_size = P.bus.rv_size;
    E.bus_p.rv_damp = P.bus.rv_damp;
    E.bus_p.rv_pre_ms = P.bus.rv_pre_ms;
    E.master = P.master;
    lfo_block(n);
    /* sample-accurate: render up to the next event (a step, a ratchet, a roll's hit), fire it, go on */
    while (done < n) {
        uint32_t part = n - done;
        if (SQ.running && P.clock == CLK_INT && SQ.frames_to_next < part)
            part = SQ.frames_to_next;
        for (k = 0; k < NPARTS; k++)
            if (SQ.sub[k].left && SQ.sub[k].gap < part)
                part = SQ.sub[k].gap;
        if (part) {
            render_part(lr + 2u * done, part, gain);
            done += part;
            if (SQ.running && P.clock == CLK_INT)
                SQ.frames_to_next -= part;
            for (k = 0; k < NPARTS; k++)
                if (SQ.sub[k].left)
                    SQ.sub[k].gap -= part;
        }
        if (SQ.running && P.clock == CLK_INT && SQ.frames_to_next == 0u)
            seq_step();
        for (k = 0; k < NPARTS; k++)
            if (SQ.sub[k].left && SQ.sub[k].gap == 0u) {
                seq_fire(k, &SQ.sub[k].s);
                SQ.sub[k].left--;
                SQ.sub[k].gap = SQ.sub[k].left ? step_frames(SQ.count) / SQ.sub[k].s.ratchet : 0u;
            }
    }
    {
        uint32_t us = (plat_ticks24() - t0) / PLAT_TICKS_PER_US;
        if (us > render_us_max)
            render_us_max = us;
    }
}

/* 1 kHz: MIDI clock out while the internal clock runs (24 a quarter) */
void app_tick(void)
{
    static float acc;
    static uint8_t was_running;
    if (P.clock != CLK_INT) {
        was_running = 0;
        return;
    }
    if (SQ.running && !was_running) {
        plat_midi_send(0x0Fu | 0xFAu << 8, TO_USB | TO_BLE);
        acc = 0;
    } else if (!SQ.running && was_running)
        plat_midi_send(0x0Fu | 0xFCu << 8, TO_USB | TO_BLE);
    was_running = SQ.running;
    if (!SQ.running)
        return;
    acc += seq_bpm() * 24.0f / 60000.0f;
    while (acc >= 1.0f) {
        acc -= 1.0f;
        plat_midi_send(0x0Fu | 0xF8u << 8, TO_USB | TO_BLE);
        midi_clock_out++;
    }
}

void app_panic(void)
{
    ev_push(EV_PANIC, 0, 0, 0, 0, 0);
    SQ.want_stop = 1;
}

/* --------------------------------------------------------------- the project --- */
static void patterns_clear(void)
{
    int p, i;
    T.magic = PATT_MAGIC;
    for (p = 0; p < NPARTS; p++)
        for (i = 0; i < SEQ_MAX; i++) {
            step_t *s = &T.step[p][i];
            s->slice = SEQ_OFF;
            s->vel = 100;
            s->pitch = 0;
            s->ratchet = 1;
            s->chance = 100;
        }
}

static void project_defaults(void)
{
    int i;
    for (i = 0; i < (int)sizeof P; i++)
        ((uint8_t *)&P)[i] = 0;
    P.magic = PROJ_MAGIC;
    P.version = PROJ_VERSION;
    for (i = 0; i < NPARTS; i++) {
        part_t *pt = &P.part[i];
        sd_defaults(&pt->p);
        pt->p.voices = 2;                /* keys played together ring together */
        pt->p.level = 0.7f;
        pt->p.pan = 0.0f;
        pt->seq_len = 16;

    }
    sd_defaults(&P.bus);
    P.bus.delay_ms = 250.0f;
    P.bus.delay_fb = 0.35f;
    P.bus.rv_size = 0.5f;
    P.master = 0.9f;
    P.bpm10 = 960;
    P.div = 1;

    P.theme = 2;
    P.lfo_rate = 2.0f;
    P.lfo_depth = 0.3f;
    P.lfo_div = 0;                       /* FREE */
    P.lfo_part = NPARTS;
    P.delay_sync = 5;                    /* 1/8 dotted */
    P.colour_amt = 0.4f;
    for (i = 0; i < NPARTS; i++) {       /* a little space on every part, the delay on none */
        P.part[i].p.send_rv = 0.15f;
        P.part[i].p.decay = 0.0f;        /* (0: to the sample's end) */
    }
}

/* part p's sample's cuts as its slices (a new sample), or its own kept (keep_marks: a project loaded) */
static void slot_cuts(int part, int keep_marks)
{
    part_t *pt = &P.part[part];
    const kit_sample_t *s = SMP(part);
    int i;
    if (!keep_marks) {                   /* a new sample plays whole (PLAYS AS: its cuts are there to choose) */
        pt->p.slices = 0;
        pt->p.marked = 0;
        for (i = 0; i < SD_MAX_SLICES; i++)
            pt->p.mark[i] = s->mark[i];
        pt->p.start = 0.0f;
        pt->p.end = 1.0f;
        pt->p.loop = SD_LOOP_OFF;
        pt->sync = 0;
    }
    sd_sanitize(&pt->p);
    if (part == cur_part && cur_slice >= (pt->p.slices >= 2 ? pt->p.slices : 1))
        cur_slice = 0;
}

/* the slot table: kept as soon as a load is done (no SAVE needed for a sample), read at boot */
static void slots_save(void)
{
    slots_rec_t r;
    int k;
    memset(&r, 0, sizeof r);
    r.magic = SLOTS_MAGIC;
    for (k = 0; k < NPARTS; k++) {
        r.e[k].src = SL[k].src;
        r.e[k].demo = SL[k].demo;
        r.e[k].off = SL[k].off;
        r.e[k].size = SL[k].size;
    }
    plat_store_save(OBJ_SLOTS, &r, sizeof r);
}
static uint8_t legacy_from;              /* 1 the slots, 2 the project came from the layout before (saved anew at once) */
/* an object as the layout before 25-12 kept it (app.h SLP_LEGACY_*: inside the store's keep slot), read in place once:
 * the copy with the highest seq whose header and payload check (storage.c's record: magic, type, seq, len, crc, hcrc),
 * n bytes into dst. The new layout's own copy always wins; nothing is ever written there again. -1: none */
static int legacy_load(uint32_t base, uint32_t obj, void *dst, uint32_t n)
{
    const uint8_t *best = 0;
    uint32_t c, best_seq = 0;
    for (c = 0; c < 2u; c++) {
        const uint8_t *h = plat_data(base + c * 4096u);
        uint32_t seq;
        if (!h || kit_rd32(h) != 0x30583058u || kit_rd16(h + 4) != obj || kit_rd32(h + 12) != n || n > 4096u - 256u ||
            crc32_more(0, h, 28) != kit_rd32(h + 28) || crc32_more(0, h + 256, n) != kit_rd32(h + 16))
            continue;
        seq = kit_rd32(h + 8);
        if (!best || seq > best_seq) { best = h; best_seq = seq; }
    }
    if (!best) return -1;
    memcpy(dst, best + 256, n);
    return (int)n;
}
static void slots_load(void)
{
    slots_rec_t r;
    int k, ok = plat_store_load(OBJ_SLOTS, &r, sizeof r) == (int)sizeof r && r.magic == SLOTS_MAGIC;
    if (!ok && legacy_load(SLP_LEGACY_SLOTS, OBJ_SLOTS, &r, sizeof r) == (int)sizeof r && r.magic == SLOTS_MAGIC) {
        ok = 1;                          /* the slot table from before 25-12: kits now past the pool fall back (slot_pool) */
        legacy_from = 1;
    }
    for (k = 0; k < NPARTS; k++) {
        if (ok && r.e[k].src == SLOT_POOL) slot_pool(&SL[k], r.e[k].off, r.e[k].size, k & 1);
        else slot_demo(&SL[k], ok ? r.e[k].demo & 1u : (k == 1 || k == 3));   /* new: the break on 1 and 3, the stab on 2 and 4 */
    }
}

static void engine_from_project(void)
{
    int i, k;
    uint32_t f = plat_lock();
    for (k = 0; k < NPARTS; k++) {
        sd_instance *in = &E.in[k];
        in->p = P.part[k].p;
        for (i = 0; i < SD_MAX_SLICES; i++)
            in->nlock[i] = 0;
        sd_set_sample(&E, k, &SMP(k)->s);
    }
    for (i = 0; i < P.nlocks && i < PROJ_LOCKS; i++)
        if (P.lock[i].part < NPARTS && P.lock[i].slice < SD_MAX_SLICES)
            sd_lock_set(&E.in[P.lock[i].part], P.lock[i].slice, P.lock[i].off, &P.lock[i].bits);
    plat_unlock(f);
}

/* the engine's locks into the project (before a save) */
static void project_take_locks(void)
{
    int k, s, j, n = 0;
    for (k = 0; k < NPARTS; k++) {
        sd_instance *in = &E.in[k];
        for (s = 0; s < SD_MAX_SLICES; s++)
            for (j = 0; j < in->nlock[s] && n < PROJ_LOCKS; j++, n++) {
                P.lock[n].part = (uint8_t)k;
                P.lock[n].slice = (uint8_t)s;
                P.lock[n].off = in->lock[s][j].off;
                P.lock[n].bits = in->lock[s][j].bits;
            }
    }
    P.nlocks = (uint16_t)n;
}

static int project_save(void)
{
    int r;
    project_take_locks();
    r = plat_store_save(OBJ_PROJECT, &P, sizeof P);
    if (r == 0)
        r = plat_store_save(OBJ_PATTERN, &T, sizeof T);
    if (r == 0)
        r = plat_store_save(OBJ_MELODY, &M, sizeof M);
    if (r == 0)
        dirty = 0;
    return r;
}

static void project_load(void)
{
    int k, i, fresh = 0;
    if ((plat_store_load(OBJ_PROJECT, &P, sizeof P) != (int)sizeof P || P.magic != PROJ_MAGIC || P.version != PROJ_VERSION) &&
        (legacy_load(SLP_LEGACY_PROJECT, OBJ_PROJECT, &P, sizeof P) != (int)sizeof P || P.magic != PROJ_MAGIC ||
         P.version != PROJ_VERSION || !(legacy_from |= 2))) {
        project_defaults();
        fresh = 1;
    }
    if (plat_store_load(OBJ_PATTERN, &T, sizeof T) != (int)sizeof T || T.magic != PATT_MAGIC)
        patterns_clear();
    mel_load();
    for (k = 0; k < NPARTS; k++) {
        part_t *pt = &P.part[k];
        sd_sanitize(&pt->p);
        if (pt->seq_len < 1u || pt->seq_len > SEQ_MAX) pt->seq_len = 16;
        if (pt->keys > 1u) pt->keys = 0;
        if (pt->play > 1u) pt->play = 0;
        pt->mute = pt->mute ? 1 : 0;
        pt->sync = pt->sync ? 1 : 0;
        for (i = 0; i < SEQ_MAX; i++) {
            step_t *s = &T.step[k][i];
            if (s->slice < SEQ_OFF || s->slice > SD_MAX_SLICES) s->slice = SEQ_OFF;
            if (s->vel < 1u || s->vel > 127u) s->vel = 100;
            if (s->ratchet < 1u || s->ratchet > 4u) s->ratchet = 1;
            if (s->chance < 1u || s->chance > 100u) s->chance = 100;
            if (s->pitch < -24 || s->pitch > 24) s->pitch = 0;
        }
    }
    sd_sanitize(&P.bus);
    if (!(P.master >= 0.0f && P.master <= 1.0f)) P.master = 0.9f;
    if (P.bpm10 < 400u || P.bpm10 > 2500u) P.bpm10 = 960;
    if (P.div > 2u) P.div = 1;
    if (P.swing > 75u) P.swing = 0;
    if (P.midi_ch > 16u) P.midi_ch = 0;
    if (P.clock > 1u) P.clock = 0;
    if (P.lfo_shape >= LFO_NSHAPE) P.lfo_shape = 0;
    if (P.lfo_target >= NLFO_TARGETS) P.lfo_target = 0;
    if (P.lfo_part > NPARTS) P.lfo_part = NPARTS;
    if (P.lfo_div > 7u) P.lfo_div = 0;
    if (P.delay_sync >= NDSYNC) P.delay_sync = 0;
    if (!(P.lfo_rate >= 0.05f && P.lfo_rate <= 20.0f)) P.lfo_rate = 2.0f;
    if (!(P.lfo_depth >= 0.0f && P.lfo_depth <= 1.0f)) P.lfo_depth = 0.3f;
    if (!(P.kit_pitch >= -24.0f && P.kit_pitch <= 24.0f)) P.kit_pitch = 0.0f;
    if (!(P.kit_fine >= -100.0f && P.kit_fine <= 100.0f)) P.kit_fine = 0.0f;
    if (P.colour >= COLOUR_N) P.colour = COLOUR_OFF;
    if (!(P.colour_amt >= 0.0f && P.colour_amt <= 1.0f)) P.colour_amt = 0.4f;
    slots_load();
    for (k = 0; k < NPARTS; k++)
        slot_cuts(k, fresh ? 0 : 1);     /* a project of its own: its slices as kept; a new one: the samples' cuts */
}

static void net_init(void);              /* net.c */

/* the shared delay and reverb: their lines in the pool (sd_space_floats() for this configuration: 45,674 floats,
 * 178 KB, one set for all four parts) */
#define SPACE_FLOATS 45674u
static float space_mem[SPACE_FLOATS] PLAT_POOL;

void app_init(void)
{
    int k;
    sd_init(&E);
    two_cores = plat_cpu2_set(1) == 0;   /* (only now, at power-on: else one core does all four parts) */
    net_init();
    if (!sd_attach_memory(&E, space_mem, SPACE_FLOATS))
        plat_log("SLOPLER: delay/reverb memory short");
    SQ.step = -1;
    SQ.rnd = 12345u;
    for (k = 0; k < NPARTS; k++) last_played[k] = -1;
    project_load();
    if (legacy_from) {                   /* moved out of the store's keep slot: kept at their new place at once */
        if (legacy_from & 2u) plat_store_save(OBJ_PROJECT, &P, sizeof P);
        if (legacy_from & 1u) slots_save();
        legacy_from = 0;
    }
    engine_from_project();
}

/* the companion's files: the project and its tracks */
int app_file_busy(void) { return SQ.running; }
void app_file_changed(uint32_t obj)
{
    if (obj != OBJ_PROJECT && obj != OBJ_PATTERN)
        return;
    project_load();
    engine_from_project();
    dirty = 0;
}

static volatile uint8_t net_changed;     /* net.c heard something the screen shows */
#include "net.c"
#include "ui.c"

/* ------------------------------------------------------- host checks --- */
#ifdef PLAT_HOST
/* the simulator's reboot: what RAM loses on the FM-1, lost here too, so a test of what SAVE kept can't pass on what
 * was still in memory */
void app_host_reboot(void)
{
    int k;
    memset(&P, 0, sizeof P); memset(&T, 0, sizeof T); memset(&E, 0, sizeof E);
    memset(SL, 0, sizeof SL); memset(&PV, 0, sizeof PV); pv_part = -1;
    dirty = 0; cur_part = 0; cur_slice = 0;
    for (k = 0; k < NPARTS; k++) last_played[k] = -1;
    ev_w = ev_r = 0;
    memset(&SQ, 0, sizeof SQ); SQ.step = -1;
    pf_held = 0; pf_part = 0;
    memset(&MF, 0, sizeof MF); memset(cap, 0, sizeof cap);
    midi_clock_out = 0; render_us_max = 0; gain_now = 0;
    memset(&N, 0, sizeof N);
    ui_host_reboot();
}
#endif
int app_expect(const char *what, int *got)
{
    static const char *const T_[] = {"slices", "kit_src", "sample", "running", "step", "page", "cur_slice", "hits",
        "last_slice", "voices_on", "dirty", "preview", "pitch10", "reverse", "seq_on", "render_us", "clock_out", "keys",
        "lfo", "level100", "bpm", "locks", "net_state", "net_kits", "want_src", "kit_size", "part", "hits_all",
        "seq_on_all", "pan100", "send_rv100", "link", "role", "tune_on", "bass_on", "mel_live", "mel_voice", "key", "scale", "link_all", "link_seq", "held_out", "pattern", "pattern_next", "song", "patterns", "store_refused", "pool_hi", "sync", "hub", "kit_bpm100", "kit_ms", "kit_rate"};
    uint32_t i;
    for (i = 0; i < sizeof T_ / sizeof T_[0]; i++) {
        const char *a = what, *b = T_[i];
        while (*a && *a == *b) a++, b++;
        if (*a || *b)
            continue;
        switch (i) {
        case 0: *got = PP.slices; break;
        case 1: *got = SL[cur_part].src; break;
        case 2: *got = SLOT(cur_part)->demo;   /* the demo the part plays (a browse plays it at once, takes it at rest) */ break;
        case 3: *got = SQ.running; break;
        case 4: *got = track_step(cur_part); break;
        case 5: *got = ui_page(); break;
        case 6: *got = cur_slice; break;
        case 7: *got = (int)E.hits[cur_part]; break;
        case 8: *got = E.hit_slice[cur_part]; break;
        case 9: { int v, c = 0; for (v = 0; v < SD_VOICES; v++) c += E.in[cur_part].v[v].active; *got = c; } break;
        case 10: *got = dirty; break;
        case 11: *got = pv_part; break;
        case 12: *got = (int)(PP.pitch * 10.0f + (PP.pitch < 0 ? -0.5f : 0.5f)); break;
        case 13: *got = PP.reverse; break;
        case 14: { int s, c = 0; for (s = 0; s < SEQ_MAX; s++) c += T.step[cur_part][s].slice != SEQ_OFF; *got = c; } break;
        case 15: *got = (int)render_us_max; break;
        case 16: *got = (int)midi_clock_out; break;
        case 17: *got = PART.keys; break;
        case 18: *got = P.lfo_target; break;
        case 19: *got = (int)(PP.level * 100.0f + 0.5f); break;
        case 20: *got = (int)(seq_bpm() + 0.5f); break;
        case 21: { int s, c = 0; for (s = 0; s < SD_MAX_SLICES; s++) c += E.in[cur_part].nlock[s]; *got = c; } break;
        case 22: *got = N.state; break;
        case 23: *got = N.listed; break;
        case 24: *got = N.dl_part; break;
        case 25: *got = (int)SL[cur_part].size; break;
        case 26: *got = cur_part; break;
        case 27: { int k, c = 0; for (k = 0; k < NPARTS; k++) c += (int)E.hits[k]; *got = c; } break;
        case 28: { int k, s, c = 0; for (k = 0; k < NPARTS; k++) for (s = 0; s < SEQ_MAX; s++) c += T.step[k][s].slice != SEQ_OFF; *got = c; } break;
        case 29: *got = (int)(PP.pan * 100.0f + (PP.pan < 0 ? -0.5f : 0.5f)); break;
        case 42: *got = link_on() ? LS.cc[8] : M.cur; break;
        case 43: *got = link_on() ? LS.cc[9] - 1 : mel_next; break;
        case 44: *got = link_on() ? LS.cc[7] >> 2 & 1 : M.song; break;
        case 45: { int s, c = 0; for (s = 0; s < MPATS; s++) c += mel_has(s); *got = c; } break;
        case 46: *got = (int)store_refused; break;
        case 47: *got = (int)POOL_HI; break;
        case 48: *got = P.part[cur_part].sync; break;
        case 49: *got = SL[cur_part].hub; break;
        case 50: *got = (int)(SL[cur_part].bpm * 100.0f + 0.5f); break;
        case 51: *got = SL[cur_part].s.s.rate ? (int)((uint64_t)SL[cur_part].s.s.len * 1000u / SL[cur_part].s.s.rate) : 0; break;
        case 52: *got = (int)SL[cur_part].s.s.rate; break;
        case 31: *got = link_on(); break;
        case 32: *got = LU.role; break;
        case 33: { int s, c = 0; for (s = 0; s < SEQ_MAX; s++) c += s < MSTEPS && MP.tune[s]; *got = c; } break;
        case 34: { int s, c = 0; for (s = 0; s < SEQ_MAX; s++) c += s < MSTEPS && MP.bass[s]; *got = c; } break;
        case 35: *got = mel_live; break;
        case 36: *got = MK.voice; break;
        case 37: *got = M.key; break;
        case 38: *got = M.scale; break;
        case 39: *got = LU.all; break;
        case 40: *got = LU.seq; break;
        case 41: { int s, c = 0; for (s = 0; s < NKEYS; s++) c += LU.hch[s] != 0; *got = c; } break;
        case 30: *got = (int)(PP.send_rv * 100.0f + 0.5f); break;
        }
        return 1;
    }
    return 0;
}
