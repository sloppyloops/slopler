// Sample Drum engine: two instances, each a sample player with slices, pitch, envelope and
// (later) effects. Portable C99: no hardware, no libc, no allocation. The same code runs on the
// module (STM32F429, float FPU) and in the browser (WebAssembly); build with -ffp-contract=off
// so both compute the same numbers.
#ifndef SD_ENGINE_H
#define SD_ENGINE_H
#include <stdint.h>
// a firmware's own settings (SD_RATE, SD_INSTANCES, SD_IMA, SD_MARKS ...), when it has the file on its include
// path: the same values for every unit that includes the engine
#if defined(__has_include)
#if __has_include("sd_config.h")
#include "sd_config.h"
#endif
#endif
// SD_HOT: where the engine's code goes; a target whose flash is slow to run from (the FM-1: XIP, its cache shared
// with the UI) puts it all in RAM (a section attribute). Default: nowhere special
#ifndef SD_HOT
#define SD_HOT
#endif
#include "ima.h"

#include "rate.h"           // SD_RATE (48000 by default) and what depends on it
#ifndef SD_INSTANCES
#define SD_INSTANCES 2
#endif
#ifndef SD_VOICES
#define SD_VOICES 4          // slots per instance: hits, roll repeats, the WHOLE playhead, fades
#endif
#define SD_MAX_SLICES 16
#define SD_INST(i) ((unsigned)(i) % SD_INSTANCES)   // an instance number in range (2: the same as i & 1)
#define SD_FADE SD_FADE_FRAMES   // 2 ms edge fades

// SD_IMA 1: samples may also be IMA ADPCM read in place (ima.h; the FM-1's flash). Off by default, so
// sd_sample stays {data, len, rate} (Sample Drum's initialisers) and PCM16 is the only format.
#ifndef SD_IMA
#define SD_IMA 0
#endif
// SD_SEND_BUS 1: the instances are parts of one mix (a groovebox): each with its pan and its sends, and one delay
// and one reverb shared by all (memory for one), fed by the sends. sd_render's stereo out is the mix. Off by
// default: each instance has its own delay and reverb and its own output jack (Sample Drum).
#ifndef SD_SEND_BUS
#define SD_SEND_BUS 0
#endif
// SD_MARKS 1: slices at chosen points (sd_params.mark), not only equal parts. Off by default: it adds to
// sd_params, which Sample Drum's presets store whole.
#ifndef SD_MARKS
#define SD_MARKS 0
#endif
enum { SD_FMT_PCM16, SD_FMT_IMA4 };
typedef struct {
    const int16_t *data;     // mono PCM (SD_FMT_PCM16)
    uint32_t len;            // samples
    uint32_t rate;           // Hz
#if SD_IMA
    int fmt;                 // SD_FMT_*: 0 = PCM16 in data
    const uint8_t *ima;      // SD_FMT_IMA4: the nibbles and their checkpoints (ima.h), read in place
    const uint8_t *ckpt;
#endif
} sd_sample;

enum { SD_LOOP_OFF, SD_LOOP_FWD, SD_LOOP_PINGPONG };
enum { SD_ORDER_SEL, SD_ORDER_FWD, SD_ORDER_REV, SD_ORDER_RND, SD_ORDER_SEQ };
#define SD_SEQ_STEPS 16
#define SD_SEQ_REST (-1)
#define SD_SEQ_ALL 16       // a step that plays the whole wave
#define SD_RPT_INF 17
#define SD_CV_WHOLE 0.9f     // slice CV at or above this plays the whole wave
enum { SD_CV2_NONE, SD_CV2_PITCH, SD_CV2_START, SD_CV2_END, SD_CV2_LEVEL, SD_CV2_DECAY, SD_CV2_CHANCE, SD_CV2_VARY, SD_CV2_RPT, SD_CV2_COUNT };

typedef struct {
    // main page
    float pitch;             // semitones, -24..+24
    float fine;              // cents, -100..+100
    float start, end;        // 0..1 of the sample (start < end)
    int slices;              // 0 (whole start..end) or 2..16
    int slice;               // browse selection: 0..slices-1, or slices = ALL (play the whole wave)
    float level;             // 0..1
    // PLAY page
    int loop;                // SD_LOOP_*
    int reverse;
    int choke;               // a new hit fades the sounding one out
    int voices;              // 1 = retrigger (default: a new hit cuts the old with a 2 ms fade), 2 = overlap
    // SLICE page: how hits pick slices and how a slice plays (its rule)
    int order;               // SD_ORDER_*: which slice a hit plays
    int rpt;                 // repeats per hit: 1 = plain, 2..16, 17 = until the next hit
    int len_div;             // repeat length: 1/2 1/3 1/4 1/6 1/8 1/12 1/16 of the unit (gap between hits,
                             // or the slice's own length when playing WHOLE)
    float chance;            // 0..1: how often the rule fires (otherwise the slice plays plainly)
    float vary;              // -1..1 per repeat: < 0 pitch falls and fades, > 0 pitch rises
    float gate_len;          // 0.1..1 of each repeat
    // AMP/ENV page
    float attack, hold, decay;   // seconds (decay 0 = hold to the end)
    float acurve, dcurve;        // -1..1 (0 linear)
    // effect pages (chain: drive / fold / crush -> delay / reverb); DSP in the effects step
    int drive_on; float drive, drive_tone, drive_mix;
    int fold_on; float fold, fold_sym, fold_mix;
    int crush_on; float crush_bits, crush_rate, crush_mix;
    int delay_on; float delay_ms, delay_fb, delay_tone, delay_mix;
    int reverb_on; float rv_size, rv_damp, rv_pre_ms, rv_mix;
    // CV page: CV 1 = slice index; CV 2 = assignable
    int cv2_target; float cv2_amount;
    // the step pattern (ORDER SEQ): each hit plays the next step's slice (SD_SEQ_REST: nothing,
    // SD_SEQ_ALL: the whole wave); the slice's rule and locks give each step its stutter and effects
    int seq_len;
    int seq[SD_SEQ_STEPS];
#if SD_SEND_BUS
    float pan;               // -1 left .. 1 right
    float send_dly, send_rv; // 0..1 into the shared delay and reverb
#endif
#if SD_MARKS
    // slices at chosen points instead of equal parts (onsets, or moved by hand): marked 1, slice k
    // starts at mark[k] (0..1 of start..end, rising; mark[0] is 0), the last ends at end
    int marked;
    float mark[SD_MAX_SLICES];
#endif
} sd_params;
_Static_assert(sizeof(sd_params) % 4u == 0, "sd_params: 4-byte fields (pcopy)");

enum { SD_ROLE_HIT, SD_ROLE_MAIN, SD_ROLE_REPEAT };
typedef struct {
    int active;
    int role;                // SD_ROLE_*: a plain hit, the WHOLE playhead, a roll repeat
    int slice;               // whose locks apply (-1 = none)
    float pitch_off;         // semitones from VARY
    float gain;              // level from VARY
    float duck, duck_to;     // the WHOLE playhead ducks under a roll (2 ms ramps)
    uint32_t gate_left;      // frames until a gated repeat fades out (0 = no gate)
    uint64_t pos;            // 32.32 fixed point, sample index in the source
    uint64_t lo, hi;         // region (fixed point) this voice plays
    int dir;                 // +1 / -1
    uint32_t age;            // frames since the hit
    uint32_t fade_out;       // frames left of a choke / stop fade (0 = none)
    float env;               // last envelope value (for the meter)
    int tag;                 // whose voice it is (a key: sd_release_tag lets it go); 0 = nobody's
#if SD_IMA
    sd_ima_cache ic;         // SD_FMT_IMA4: the block this voice reads, decoded
#endif
} sd_voice;

#define SD_HB1 8                 // halfband coefficients, 48 <-> 96 kHz
#define SD_HB2 4                 // and 96 <-> 192 kHz (4x oversampling)
typedef struct {                // effect state per instance (engine/fx.c)
    float u1x[SD_HB1], u1y[SD_HB1], d1x[SD_HB1], d1y[SD_HB1], u2x[SD_HB2], u2y[SD_HB2], d2x[SD_HB2], d2y[SD_HB2];
    float drive_u, drive_sq, fold_u, tone_lp, dc_x, dc_y, hold, hold_ph;   // drive_sq: sqrt(1 + drive_u^2), < 0 = not known
    float wet_drive, wet_fold, wet_crush;        // smoothed mix (0 = off)
    float g_drive, g_fold, sym, step, rate, tone;
    uint32_t n;                                  // samples processed (targets every 16)
    float t_g_drive, t_step, t_rate;             // targets (exp2 once per 16 samples)
    float os;                                    // 0..1: the oversampled drive / fold path in use
    int lite;                                    // CPU guard: drive / fold at the base rate (no oversampling)
} sd_fx;

typedef struct { float *b; int n, p; } sd_line;            // circular delay line
#define SD_SPACE_LINES 13
typedef struct {                // delay + reverb state per instance (engine/space.c)
    int ready;                  // memory attached
    sd_line delay;
    float *rv; int rv_n, rv_p, rv_base[SD_SPACE_LINES];   // the reverb's lines: one ring, a shared write pointer
    float d_send, d_dry, d_wet, d_time, d_time1, d_lp, d_hp, d_tone, d_fb;
    float r_send, r_dry, r_wet, r_decay, r_damp, r_pre, r_bw, r_lpl, r_lpr, lfo;
    uint32_t n, d_quiet, r_quiet;               // samples; how long each has been silent (it sleeps)
    float d_a, t_decay;                         // per block: delay tone coefficient, tank decay target
    float dnx[SD_HB1], dny[SD_HB1], upx[SD_HB1], upy[SD_HB1];   // reverb: 48 <-> 24 kHz halfbands
    int phase; float xa, w1;                    // the pair being collected / the held second output
    float o1s, o1c, o2s, o2c;                   // tank LFOs (rotating oscillators)
} sd_space;

typedef struct { uint16_t off; uint32_t bits; } sd_lock;   // a slice's own value for one parameter
#define SD_LOCKS 24

typedef struct {
    sd_params p;             // the instance's values (what the panel edits outside a slice)
    sd_params eff;           // p + the locks of the slice sounding now (effects, level)
    sd_lock lock[SD_MAX_SLICES][SD_LOCKS];
    uint8_t nlock[SD_MAX_SLICES];
    sd_fx fx;
    sd_space sp;
    const sd_sample *s;
    sd_voice v[SD_VOICES];
    float slice_cv;          // CV 1: -1 = none; else 0..1 picks the slice (>= SD_CV_WHOLE: the whole wave)
    float cv2;               // CV 2: -1 = none; else 0..1 (0..5 V) to the CV page's target
    float cv_pitch;          // CV 3: semitones added to the pitch (1 V/oct; 0 = none)
    uint32_t now;            // frames rendered
    uint32_t last_hit, gap;  // for repeat lengths: the time between the last two hits
    int have_gap;
    int step;                // FWD / REV / RND: the slice of the last hit
    int cur_slice;           // slice sounding now (its locks drive effects and level); -1 none
    uint32_t rng;
    // gate / WHOLE
    int whole;               // the WHOLE playhead runs
    int sustain;             // started by a gate (stops when it falls)
    uint32_t gate_t0;
    int last_main_slice;     // WHOLE: slice the playhead was in
    // roll (repeats) in progress
    int roll_on, roll_slice, roll_i, roll_n, roll_whole;
    uint32_t roll_len, roll_next;
    float peak;              // output meter, decays
    float vel;               // the hit's velocity, 0..1 (1: a trigger, a gate; a key's own with sd_trigger_slice)
    float key_pitch;         // semitones added to the hit's voices (a key played chromatically; 0 otherwise)
    int tag, roll_tag;       // the tag a hit's voices get (sd_trigger_slice's; 0 otherwise), the roll's
} sd_instance;

#if SD_SEND_BUS
#define SD_BUS_FRAMES 256
typedef struct { float l[SD_BUS_FRAMES], r[SD_BUS_FRAMES], d[SD_BUS_FRAMES], v[SD_BUS_FRAMES]; } sd_mix;   // a mix and its sends
#else
typedef struct sd_mix_none sd_mix;      // (no mix without the bus: each instance has its own jack)
#endif
typedef struct {
    sd_instance in[SD_INSTANCES];
    int lite;                // set by the platform when the CPU is short: drive / fold skip oversampling
    // what each instance's hits played (tests, the app): how many hits made a sound, and the last
    // one's slice (SD_SEQ_ALL = the whole wave); rests and hits without a sample do not count
    uint32_t hits[SD_INSTANCES];
    int hit_slice[SD_INSTANCES];
    int last_order[SD_INSTANCES];   // ORDER of the previous hit: entering the pattern starts at step 1
#if SD_SEND_BUS
    // the shared delay and reverb: their settings are bus_p's delay_* and rv_* (delay_on / reverb_on: the sends
    // open), the memory sd_attach_memory's; the mix and the sends gathered here a block at a time
    sd_space bus;
    sd_params bus_p;
    float bus_dg, bus_rg;           // the sends' gates as they ramp (on / off without a click)
    uint32_t bus_dq, bus_rq;        // frames the delay / the reverb have been silent (they sleep)
    sd_mix mix;
    float master;                   // the mix's level, 0..1 (1)
#endif
} sd_engine;

void sd_init(sd_engine *e);
void sd_defaults(sd_params *p);
void sd_sanitize(sd_params *p);                     // every field into its range (presets, USB)
void sd_set_sample(sd_engine *e, int inst, const sd_sample *s);
void sd_trigger(sd_engine *e, int inst);            // a trigger: one hit
// a hit on slice k, whatever ORDER says (a key per slice); k == slices (2 or more): ALL, the whole
// wave. With sustain, ALL runs while held (sd_gate's rules). The hit's rule, locks and choke apply.
void sd_trigger_slice(sd_engine *e, int inst, int k, int sustain, float vel, float semitones);
// vel 0..1 scales the hit and its repeats; semitones transposes them (a key in chromatic play)
void sd_release(sd_engine *e, int inst);            // what a sustained hit holds is let go
// the tag the next sd_trigger_slice gives its voices (a key: 1..), and the voices (and a roll) of a tag let go
// with the 2 ms fade (a key released while the slice plays in GATE play, a looped note)
void sd_set_tag(sd_engine *e, int inst, int tag);
void sd_release_tag(sd_engine *e, int inst, int tag);
void sd_gate(sd_engine *e, int inst, int on);       // a gate: hit on the rising edge; when it falls after
                                                    // more than 50 ms, a WHOLE run stops (sustain)
// Slice locks: a slice's own value for a parameter (off = offsetof(sd_params, field); all fields are 4 bytes)
void sd_lock_set(sd_instance *in, int slice, uint16_t off, const void *value);
int sd_lock_get(const sd_instance *in, int slice, uint16_t off, void *value);   // 1 if locked
void sd_lock_clear(sd_instance *in, int slice, uint16_t off);
void sd_effective(const sd_instance *in, int slice, sd_params *out);           // p with that slice's locks
// Render `frames` stereo frames: left = instance 1, right = instance 2 (the module's two jacks).
void sd_render(sd_engine *e, int16_t *out, int frames);
#if SD_SEND_BUS
// The render in two shares (two cores): each clears its mix and renders its parts into it (the parts touch nothing
// of each other's), then one adds the other's in and runs the bus. sd_render does all of it on one.
void sd_mix_clear(sd_mix *m, int frames);
void sd_render_parts(sd_engine *e, int first, int count, int frames, sd_mix *m);   // frames <= SD_BUS_FRAMES
void sd_bus_mix(sd_engine *e, int16_t *out, int frames, const sd_mix *other);     // other: 0 or the other share
#endif
void sd_fx_tables(void);                            // the effects' tables (sd_init builds them)
// Which slice a SEL hit plays now (for the screen and tests); == slices means ALL (whole wave).
int sd_current_slice(const sd_instance *in);
void sd_seq_reset(sd_engine *e, int inst);   // the next hit plays the pattern's step 1
int sd_nslices(const sd_params *p);                 // 1 when slicing is off
// The region of a slice, 0..1 of the sample (for the screen).
void sd_slice_region(const sd_params *p, int k, float *lo, float *hi);

// Delay and reverb need sd_space_floats() floats of memory per instance (~0.6 MB); without
// sd_attach_memory() they are skipped. Returns 0 if mem is too small.
int sd_attach_memory(sd_engine *e, float *mem, uint32_t floats);
uint32_t sd_space_floats(void);                     // all of it (delay, pre-delay, reverb tank)
uint32_t sd_space_fast_floats(void);                // the reverb tank part (wants fast memory)
// the module: delay and pre-delay in SDRAM (slow, one instance after the other), the tanks in SRAM
int sd_attach_memory2(sd_engine *e, float *slow, uint32_t slow_floats, float *fast, uint32_t fast_floats);
void sd_space_init(sd_space *s, float *mem);
void sd_space_init2(sd_space *s, float *mem, float *fast);
float sd_space_process(sd_space *s, const sd_params *p, float x);

// effects (engine/fx.c)
void sd_fx_reset(sd_fx *f);
float sd_fx_process(sd_fx *f, const sd_params *p, float x);   // x: full scale = 1 (one sample)
void sd_fx_block(sd_fx *f, const sd_params *p, float *buf, int n);
void sd_space_block(sd_space *s, const sd_params *p, float *buf, int n);
void sd_space_delay(sd_space *s, const sd_params *p, float *buf, int n);    // the two halves of sd_space_block
void sd_space_reverb(sd_space *s, const sd_params *p, float *buf, int n);
float sd_fx_sin_q(float t);                                  // sin(pi/2 t), for tests

// deterministic maths (no libm: identical on every target)
float sd_exp2f(float x);

#endif
