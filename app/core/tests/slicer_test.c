// Slicer tests: ORDER, slice rules (repeats on the beat to the sample, gate, chance, vary),
// WHOLE with slices as time slots, sustain, the CV zone, slice locks, no clicks.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <math.h>
#include "../engine/engine.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d ", __func__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
#define INFO(...) do { printf("  "); printf(__VA_ARGS__); printf("\n"); } while (0)

#define N 48000
static int16_t data[N];
static sd_sample smp = {data, N, SD_RATE};
static int16_t out[2 * 4096];
static sd_engine e;
static sd_instance *in;

static void marker(void) { for (int i = 0; i < N; i++) data[i] = (int16_t)((i / (N / 16)) * 1000 + 1000); }   // part k = k*1000+1000
static void sine(void) { for (int i = 0; i < N; i++) data[i] = (int16_t)(12000 * sin(2 * M_PI * 220 * i / SD_RATE)); }
static void setup(void) { sd_init(&e); sd_set_sample(&e, 0, &smp); in = &e.in[0]; in->p.level = 1; }
static void run(int frames) { while (frames > 0) { int n = frames > 4096 ? 4096 : frames; sd_render(&e, out, n); frames -= n; } }
static int one(void) { sd_render(&e, out, 1); return out[0]; }
static int part_of(int v) { return (int)((float)v / 1000.0f - 0.5f); }
static int newest(void) { int b = -1; for (int v = 0; v < SD_VOICES; v++) if (in->v[v].active && !in->v[v].fade_out && (b < 0 || in->v[v].age < in->v[b].age)) b = v; return b; }
static int part_now(void) { int v = newest(); return v < 0 ? -1 : (int)((in->v[v].pos >> 32) / (N / 16)); }

static void t_order(void) {
    marker(); setup();
    in->p.slices = 8; in->p.order = SD_ORDER_FWD;
    int ok = 1;
    for (int h = 0; h < 12; h++) { sd_trigger(&e, 0); run(200); if (part_now() != (h % 8) * 2) ok = 0; }
    CHECK(ok, "FWD: each hit plays the next slice, wrapping");
    setup(); in->p.slices = 8; in->p.order = SD_ORDER_REV;
    ok = 1;
    for (int h = 0; h < 10; h++) { sd_trigger(&e, 0); run(200); if (part_now() != (7 - h % 8) * 2) ok = 0; }
    CHECK(ok, "REV: backwards from the last slice");
    setup(); in->p.slices = 8; in->p.order = SD_ORDER_RND;
    int seen[8] = {0}, seq1[20], seq2[20];
    for (int h = 0; h < 20; h++) { sd_trigger(&e, 0); run(100); seq1[h] = part_now() / 2; if (seq1[h] >= 0 && seq1[h] < 8) seen[seq1[h]]++; }
    setup(); in->p.slices = 8; in->p.order = SD_ORDER_RND;
    for (int h = 0; h < 20; h++) { sd_trigger(&e, 0); run(100); seq2[h] = part_now() / 2; }
    int all = 1; for (int k = 0; k < 8; k++) if (!seen[k]) all = 0;
    CHECK(all, "RND reaches every slice in 20 hits");
    CHECK(!memcmp(seq1, seq2, sizeof seq1), "RND is the same on every run (module = browser)");
}

// frames (from the hit) at which repeats start
static int repeat_frames(int *at, int max, int frames) {
    int n = 0, last_i = in->roll_i;
    if (in->roll_on && in->roll_next == 0 && n < max) at[n++] = 0;
    for (int f = 0; f < frames; f++) {
        int before = in->roll_i;
        sd_render(&e, out, 1);
        if (in->roll_i != before && n < max && !(f == 0 && n == 1)) at[n++] = f;
        last_i = in->roll_i;
    }
    (void)last_i;
    return n;
}

static void t_seq(void) {
    // the step pattern: slices, a rest, ALL; wraps at its length
    marker(); setup();
    in->p.slices = 4; in->p.order = SD_ORDER_SEQ; in->p.seq_len = 5;
    int pat[5] = {2, 0, SD_SEQ_REST, SD_SEQ_ALL, 3};
    for (int i = 0; i < 5; i++) in->p.seq[i] = pat[i];
    int got[7];
    for (int h = 0; h < 7; h++) {
        sd_trigger(&e, 0); run(100);
        got[h] = in->whole ? 99 : part_now();
    }
    // slice 2 = part 8, slice 0 = part 0, the rest keeps slice 0 ringing (part 0), ALL, slice 3 = part 12, then again
    CHECK(got[0] == 8 && got[1] == 0 && got[2] == 0 && got[3] == 99 && got[4] == 12 && got[5] == 8 && got[6] == 0,
          "pattern plays in order and wraps: %d %d %d %d %d %d %d", got[0], got[1], got[2], got[3], got[4], got[5], got[6]);
    // a browse selection left on ALL does not override the pattern
    setup(); in->p.slices = 4; in->p.slice = 4; in->p.order = SD_ORDER_SEQ; in->p.seq_len = 2; in->p.seq[0] = 1; in->p.seq[1] = 3;
    sd_trigger(&e, 0); run(100);
    CHECK(!in->whole && part_now() == 4, "SEQ ignores a leftover ALL selection (part %d)", part_now());
    // a slice's lock gives its step its own stutter
    setup(); in->p.slices = 4; in->p.order = SD_ORDER_SEQ; in->p.seq_len = 2; in->p.seq[0] = 1; in->p.seq[1] = 2;
    int rp = 4; sd_lock_set(in, 2, offsetof(sd_params, rpt), &rp);
    sd_trigger(&e, 0); run(50);
    CHECK(!in->roll_on, "step 1 (slice 1): no roll");
    sd_trigger(&e, 0); run(10);
    CHECK(in->roll_on && in->roll_n == 4, "step 2 (slice 2, locked RPT 4): rolls");
}

static void t_roll_timing(void) {
    marker(); setup();
    in->p.slices = 4; in->p.rpt = 4; in->p.len_div = 2;   // 1/4
    sd_trigger(&e, 0); run(12000);                        // two hits 12000 frames apart: gap = 12000
    sd_trigger(&e, 0);
    int at[8], n = repeat_frames(at, 8, 13000);
    INFO("repeats at %d %d %d %d (gap 12000, 1/4 = every 3000)", at[0], at[1], at[2], at[3]);
    CHECK(n == 4 && at[0] == 0 && at[1] == 3000 && at[2] == 6000 && at[3] == 9000, "4 repeats exactly on the 1/4 grid of the gap");
    // triplets: 1/3 of 12000 = 4000
    setup(); in->p.slices = 4; in->p.rpt = 3; in->p.len_div = 1;
    sd_trigger(&e, 0); run(12000); sd_trigger(&e, 0);
    n = repeat_frames(at, 8, 13000);
    CHECK(n == 3 && at[1] == 4000 && at[2] == 8000, "1/3: every 4000 (%d %d)", at[1], at[2]);
    // no gap yet (first hit): the unit is the slice's own length (12000 frames for 4 slices of 1 s)
    setup(); in->p.slices = 4; in->p.rpt = 2; in->p.len_div = 0;
    sd_trigger(&e, 0);
    n = repeat_frames(at, 8, 13000);
    CHECK(n == 2 && at[1] == 6000, "first hit: 1/2 of the slice length (%d)", n > 1 ? at[1] : -1);
}

static void t_gate_vary(void) {
    sine(); setup();
    in->p.rpt = 4; in->p.len_div = 2; in->p.gate_len = 0.5f; in->p.vary = 1;
    sd_trigger(&e, 0); run(12000); sd_trigger(&e, 0);
    run(1);
    int v = newest();
    CHECK(v >= 0 && in->v[v].gate_left > 1490 && in->v[v].gate_left <= 1500, "gate 50 %% of 3000 frames: %u", v >= 0 ? in->v[v].gate_left : 0);
    run(1500);
    CHECK(in->v[v].fade_out > 0 || !in->v[v].active, "the repeat fades at its gate");
    float pitches[4]; int k = 0;
    pitches[k++] = 0;
    for (int f = 0; f < 9500 && k < 4; f++) { int before = in->roll_i; run(1); if (in->roll_i != before) { int nv = newest(); pitches[k++] = in->v[nv].pitch_off; } }
    INFO("vary +100 %%: repeat pitches %+.1f %+.1f %+.1f %+.1f semitones", pitches[0], pitches[1], pitches[2], pitches[3]);
    CHECK(fabsf(pitches[3] - 12) < 0.01f && fabsf(pitches[1] - 4) < 0.01f, "rises to +12 over the roll");
    // no clicks: curve breaks during a gated, varied roll on a sine stay near the sine's own
    sine(); setup(); in->p.rpt = 8; in->p.len_div = 4; in->p.gate_len = 0.6f; in->p.vary = -0.7f;
    sd_trigger(&e, 0); run(9600); sd_trigger(&e, 0);
    int y1 = 0, y2 = 0, worst = 0;
    for (int f = 0; f < 12000; f++) { int y = one(); int d2 = abs(y - 2 * y1 + y2); if (f > 2 && d2 > worst) worst = d2; y2 = y1; y1 = y; }
    int own = (int)(12000 * pow(2 * M_PI * 220 / SD_RATE, 2) * 1.5) + 40;
    INFO("roll on a sine: largest curve break %d (limit %d)", worst, own);
    CHECK(worst < own + 120, "no clicks in rolls (2 ms fades)");
}

static void t_chance_inf(void) {
    marker(); setup();
    in->p.rpt = 2; in->p.chance = 0.3f;
    int rolls = 0;
    for (int h = 0; h < 10000; h++) { sd_trigger(&e, 0); if (in->roll_on) rolls++; run(10); }
    INFO("chance 30 %%: %d of 10000 hits rolled", rolls);
    CHECK(rolls > 2800 && rolls < 3200, "chance holds statistically");
    // until the next hit
    setup(); in->p.rpt = SD_RPT_INF; in->p.len_div = 6;        // 1/16
    sd_trigger(&e, 0); run(16000); sd_trigger(&e, 0);
    run(16000 * 3);
    CHECK(in->roll_on && in->roll_i > 40, "INF keeps repeating (%d repeats)", in->roll_i);
    sd_trigger(&e, 0);
    CHECK(!in->roll_on || in->roll_i == 0, "a new hit ends it");
}

static void t_whole(void) {
    marker(); setup();
    in->p.slices = 4; in->p.slice = 4;                         // ALL
    CHECK(sd_current_slice(in) == 4, "browse past the last slice = ALL");
    int rp = 2, ld = 0;                                        // slice 2: 2 repeats of 1/2 its length
    sd_lock_set(in, 2, offsetof(sd_params, rpt), &rp);
    sd_lock_set(in, 2, offsetof(sd_params, len_div), &ld);
    sd_trigger(&e, 0);
    CHECK(in->whole, "ALL: the playhead runs through the wave");
    int fired = -1, parts[5] = {0};
    for (int f = 0; f < 47000; f++) {
        int y = one();
        if (fired < 0 && in->roll_on) fired = f;
        if (f == 4500) parts[0] = part_of(y);                  // slice 0
        if (f == 28500) parts[1] = part_of(y);                 // 1st repeat, half way: part 9
        if (f == 31500) parts[2] = part_of(y);                 // 2nd repeat: slice 2's start again, part 8
        if (f == 40500) parts[3] = part_of(y);                 // after the roll: the playhead, in slice 3 (part 13)
    }
    INFO("WHOLE: roll fired at frame %d (slice 2 starts at 24000); parts %d, %d, %d, %d", fired, parts[0], parts[1], parts[2], parts[3]);
    CHECK(fired >= 24000 && fired <= 24001, "slice 2's rule fires as the playhead enters it");
    CHECK(parts[0] == 1 && parts[1] == 9 && parts[2] == 8 && parts[3] == 13, "repeats replay slice 2, then the wave goes on in time");
    // sustain: a held gate stops the run when it falls; a short trigger plays on
    setup(); in->p.slices = 4; in->p.slice = 4;
    sd_gate(&e, 0, 1); run(12000); sd_gate(&e, 0, 0); run(200);
    int n = 0; for (int v = 0; v < SD_VOICES; v++) n += in->v[v].active;
    CHECK(n == 0 && !in->whole, "held gate released: WHOLE stops (2 ms fade)");
    setup(); in->p.slices = 4; in->p.slice = 4;
    sd_gate(&e, 0, 1); run(240); sd_gate(&e, 0, 0); run(12000);
    CHECK(in->whole, "a 5 ms trigger is not a hold: WHOLE plays on");
    // ALL wins over ORDER
    setup(); in->p.slices = 4; in->p.order = SD_ORDER_FWD; in->p.slice = 4;
    sd_trigger(&e, 0);
    CHECK(in->whole, "ALL plays the whole wave whatever the ORDER");
    // CV top zone = ALL
    setup(); in->p.slices = 8; in->slice_cv = 0.95f;
    CHECK(sd_current_slice(in) == 8, "CV in the top zone = ALL");
    in->slice_cv = 0.85f;
    CHECK(sd_current_slice(in) == 7, "CV just below it = the last slice");
}

static void t_locks(void) {
    marker(); setup();
    in->p.slices = 4; in->p.order = SD_ORDER_FWD;
    float up = 12, got;
    sd_lock_set(in, 1, offsetof(sd_params, pitch), &up);
    CHECK(sd_lock_get(in, 1, offsetof(sd_params, pitch), &got) && got == 12, "lock stored");
    CHECK(!sd_lock_get(in, 0, offsetof(sd_params, pitch), 0), "other slices unaffected");
    sd_trigger(&e, 0); run(100);
    uint64_t p0 = in->v[newest()].pos;
    sd_trigger(&e, 0); run(100);                                // slice 1: an octave up
    uint64_t p1 = in->v[newest()].pos;
    float lo; float hi; sd_slice_region(&in->p, 1, &lo, &hi);
    uint64_t start1 = (uint64_t)(lo * N) << 32;
    CHECK(((p1 - start1) >> 32) >= 2 * (p0 >> 32) - 2, "slice 1 plays twice as fast (%llu vs %llu)", (unsigned long long)((p1 - start1) >> 32), (unsigned long long)(p0 >> 32));
    float drive = 1; int on = 1;
    sd_lock_set(in, 2, offsetof(sd_params, drive_on), &on);
    sd_lock_set(in, 2, offsetof(sd_params, drive), &drive);
    sd_trigger(&e, 0); run(32);
    CHECK(in->eff.drive_on == 1 && in->p.drive_on == 0, "slice 2's effect lock drives the instance while it sounds");
    sd_trigger(&e, 0); run(32);
    CHECK(in->eff.drive_on == 0, "and slice 3 is clean again");
    sd_lock_clear(in, 1, offsetof(sd_params, pitch));
    CHECK(!sd_lock_get(in, 1, offsetof(sd_params, pitch), 0), "lock cleared");
}

static void t_cv2(void) {
    marker(); setup();
    in->p.cv2_target = SD_CV2_PITCH; in->p.cv2_amount = 1; in->cv2 = 0.2f;     // 1 V at 100 %: +12
    sd_trigger(&e, 0); run(1000);
    uint32_t a = (uint32_t)(in->v[newest()].pos >> 32);
    CHECK(a >= 1998 && a <= 2002, "CV 2 pitch: 1 V = an octave (moved %u in 1000 frames)", a);
    setup(); in->p.cv2_target = SD_CV2_LEVEL; in->p.cv2_amount = 1; in->cv2 = 0;
    sd_trigger(&e, 0); run(2000);
    CHECK(out[2 * 1900] == 0, "CV 2 level at 0 V: silent (%d)", out[2 * 1900]);
    in->cv2 = 1; run(2000);
    CHECK(out[2 * 1900] > 900, "at 5 V: full (%d)", out[2 * 1900]);
    setup(); in->p.cv2_target = SD_CV2_START; in->p.cv2_amount = 1; in->cv2 = 0.5f;
    sd_trigger(&e, 0); run(100);
    CHECK(part_now() == 8, "CV 2 start: 2.5 V moves start half way (part %d)", part_now());
    CHECK(in->p.start == 0, "the knob value is untouched");
    setup(); in->p.cv2_target = SD_CV2_RPT; in->p.cv2_amount = 1; in->cv2 = 0.2f;    // +3 repeats
    sd_trigger(&e, 0); run(10);
    CHECK(in->roll_on && in->roll_n == 4, "CV 2 repeats: 1 V adds 3 (roll of %d)", in->roll_n);
}

static void t_deterministic(void) {
    static int16_t a[2 * 48000], b[2 * 48000];
    for (int r = 0; r < 2; r++) {
        sine(); setup(); in->p.slices = 8; in->p.order = SD_ORDER_RND; in->p.rpt = 4; in->p.chance = 0.5f; in->p.vary = 0.4f;
        int16_t *o = r ? b : a;
        for (int k = 0; k < 8; k++) { sd_trigger(&e, 0); sd_render(&e, o + 2 * 6000 * k, 6000); }
    }
    CHECK(!memcmp(a, b, sizeof a), "same hits, same output");
}

int main(void) {
    t_order(); t_seq(); t_roll_timing(); t_gate_vary(); t_chance_inf(); t_whole(); t_locks(); t_cv2(); t_deterministic();
    printf("slicer: %s\n", fails ? "FAILED" : "all passed");
    return fails != 0;
}
