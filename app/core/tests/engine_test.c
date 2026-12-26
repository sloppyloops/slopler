// Native engine tests (gcc on the Pi): `tests/run.sh`.
// The test sample has a different constant level in each sixteenth ("marker" k*1000+1000), so
// the output says which part of the sample a voice plays.
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "../engine/engine.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d ", __func__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define N 48000
static int16_t data[N];
static sd_sample smp = {data, N, SD_RATE};
static int16_t out[2 * 96000];

static void marker_sample(void) {
    for (int i = 0; i < N; i++) data[i] = (int16_t)((i / (N / 16)) * 1000 + 1000);
}
static int marker_of(int v, float level) { return (int)((float)v / level / 1000.0f - 0.5f); }   // 0..15

static void render(sd_engine *e, int frames) { sd_render(e, out, frames); }
static int active(const sd_instance *in) { int n = 0; for (int v = 0; v < SD_VOICES; v++) n += in->v[v].active; return n; }

static void t_exp2(void) {
    float worst = 0;
    for (float x = -24.f / 12; x <= 24.f / 12; x += 0.01f) {
        float r = sd_exp2f(x) / (float)pow(2.0, x) - 1;
        if (fabsf(r) > worst) worst = fabsf(r);
    }
    CHECK(worst < 1e-5f, "exp2 error %g (1e-5 = 0.02 cents)", worst);
    CHECK(sd_exp2f(1) == 2.0f && sd_exp2f(-1) == 0.5f && sd_exp2f(0) == 1.0f, "exact powers");
}

static void t_plays_and_ends(void) {
    sd_engine e; sd_init(&e); marker_sample(); sd_set_sample(&e, 0, &smp);
    e.in[0].p.level = 1;
    render(&e, 100);
    CHECK(out[0] == 0 && out[198] == 0, "silent before a hit");
    sd_trigger(&e, 0);
    render(&e, 2000);
    CHECK(marker_of(out[2 * 1000], 1) == 0, "first part plays: %d", out[2000]);
    CHECK(out[1] == 0, "instance 2 silent");
    render(&e, N);
    CHECK(!e.in[0].v[0].active, "voice stops at the end");
    CHECK(out[2 * (N - 1100)] == 0, "silent after the end");
}

static void t_fades(void) {
    sd_engine e; sd_init(&e); marker_sample(); sd_set_sample(&e, 0, &smp);
    e.in[0].p.level = 1;
    sd_trigger(&e, 0);
    render(&e, 200);
    int worst = 0;
    for (int f = 1; f < 200; f++) { int d = out[2 * f] - out[2 * f - 2]; if (d < 0) d = -d; if (d > worst) worst = d; }
    CHECK(worst <= 1000 / SD_FADE + 3, "fade-in steps at most %d (+2 for the oversampling filters), got %d", 1000 / SD_FADE + 3, worst);
}

static void t_pitch(void) {
    sd_engine e; sd_init(&e); marker_sample(); sd_set_sample(&e, 0, &smp);
    e.in[0].p.level = 1; e.in[0].p.pitch = 12;
    sd_trigger(&e, 0);
    render(&e, N / 2 + 200);
    CHECK(!e.in[0].v[0].active, "+12 semitones: the whole sample in half the time");
    sd_init(&e); sd_set_sample(&e, 0, &smp); e.in[0].p.level = 1; e.in[0].p.pitch = -12;
    sd_trigger(&e, 0);
    render(&e, 2 * (N / 16) + 100);
    CHECK(marker_of(out[2 * (2 * (N / 16) + 50)], 1) == 1, "-12: half speed (part 1 after 2/16 s): %d", out[2 * (2 * (N / 16) + 50)]);
    sd_init(&e); sd_set_sample(&e, 0, &smp); e.in[0].p.fine = 100;
    render(&e, 1);
    sd_engine e2; sd_init(&e2); sd_set_sample(&e2, 0, &smp); e2.in[0].p.pitch = 1;
    sd_trigger(&e, 0); sd_trigger(&e2, 0);
    static int16_t o2[2 * 5000];
    sd_render(&e, out, 5000); sd_render(&e2, o2, 5000);
    CHECK(!memcmp(out, o2, sizeof o2), "100 cents = 1 semitone");
}

static void t_slices(void) {
    sd_engine e; sd_init(&e); marker_sample(); sd_set_sample(&e, 0, &smp);
    sd_instance *in = &e.in[0];
    in->p.level = 1; in->p.slices = 4;
    for (int k = 0; k < 4; k++) {
        in->p.slice = k;
        sd_trigger(&e, 0);
        render(&e, 1000);
        CHECK(marker_of(out[2 * 900], 1) == 4 * k, "slice %d starts at part %d, got %d", k, 4 * k, marker_of(out[2 * 900], 1));
        render(&e, N / 4);
        CHECK(!active(in), "slice %d stops at its end", k);
    }
    // CV picks the slice
    in->slice_cv = 0.8f; in->p.slice = 0;
    CHECK(sd_current_slice(in) == 3, "CV 0.8 of 4 slices = slice 3");
    sd_trigger(&e, 0); render(&e, 1000);
    CHECK(marker_of(out[2 * 900], 1) == 12, "CV slice plays: %d", marker_of(out[2 * 900], 1));
    // slices within start..end
    render(&e, N);                                    // let the CV hit end (voices overlap)
    in->slice_cv = -1; in->p.start = 0.5f; in->p.end = 1; in->p.slices = 2; in->p.slice = 1;
    float lo, hi; sd_slice_region(&in->p, 1, &lo, &hi);
    CHECK(lo == 0.75f && hi == 1.0f, "slice 1 of 2 in 0.5..1 = 0.75..1");
    sd_trigger(&e, 0); render(&e, 1000);
    CHECK(marker_of(out[2 * 900], 1) == 12, "it plays part 12: %d", marker_of(out[2 * 900], 1));
}

static void t_reverse_and_loops(void) {
    sd_engine e; sd_init(&e); marker_sample(); sd_set_sample(&e, 0, &smp);
    sd_instance *in = &e.in[0];
    in->p.level = 1; in->p.reverse = 1;
    sd_trigger(&e, 0); render(&e, 1000);
    CHECK(marker_of(out[2 * 900], 1) == 15, "reverse starts at the end: %d", marker_of(out[2 * 900], 1));
    render(&e, N);
    CHECK(!in->v[0].active, "reverse stops at the start");
    sd_init(&e); sd_set_sample(&e, 0, &smp); in->p.level = 1; in->p.loop = SD_LOOP_FWD; in->p.start = 0; in->p.end = 0.25f;
    sd_trigger(&e, 0); render(&e, N / 4 + 1000);
    CHECK(in->v[0].active && marker_of(out[2 * (N / 4 + 900)], 1) == 0, "forward loop back at the start: %d", marker_of(out[2 * (N / 4 + 900)], 1));
    sd_init(&e); sd_set_sample(&e, 0, &smp); in->p.level = 1; in->p.loop = SD_LOOP_PINGPONG; in->p.start = 0; in->p.end = 0.25f;
    sd_trigger(&e, 0); render(&e, N / 4 + 1000);
    CHECK(in->v[0].active && in->v[0].dir == -1 && marker_of(out[2 * (N / 4 + 900)], 1) == 3, "ping-pong turns around: %d", marker_of(out[2 * (N / 4 + 900)], 1));
}

static void t_voices_and_choke(void) {
    sd_engine e; sd_init(&e); marker_sample(); sd_set_sample(&e, 0, &smp);
    sd_instance *in = &e.in[0];
    in->p.level = 0.5f; in->p.voices = 2;       // overlap
    sd_trigger(&e, 0); render(&e, 2000);
    sd_trigger(&e, 0); render(&e, 2000);
    CHECK(in->v[0].active && in->v[1].active, "two voices overlap");
    CHECK(out[2 * 1900] == 1500, "both sound: part 1 (2000) + part 0 (1000) at half level = 1500, got %d", out[2 * 1900]);
    in->p.choke = 1;
    sd_trigger(&e, 0); render(&e, SD_FADE + 10);
    int n = active(in);
    CHECK(n == 1, "choke: the old voices faded out, %d left", n);
}

static void t_retrigger(void) {
    // default: a new hit cuts the old one, with a 2 ms fade and no click
    sd_engine e; sd_init(&e);
    for (int i = 0; i < N; i++) data[i] = 10000;              // constant: any jump is a click
    sd_set_sample(&e, 0, &smp);
    sd_instance *in = &e.in[0];
    in->p.level = 1;
    CHECK(in->p.voices == 1, "retrigger is the default");
    sd_trigger(&e, 0); render(&e, 3000);
    sd_trigger(&e, 0); render(&e, 400);
    int worst = 0;
    for (int f = 1; f < 400; f++) { int d = out[2 * f] - out[2 * f - 2]; if (d < 0) d = -d; if (d > worst) worst = d; }
    CHECK(worst <= 2 * 10000 / SD_FADE + 2, "the cut is a crossfade, largest step %d", worst);
    CHECK(active(in) == 1, "only the new hit sounds after 2 ms");
    // many fast hits: never more than the fading one plus the new one
    for (int k = 0; k < 10; k++) { sd_trigger(&e, 0); render(&e, 30); }
    CHECK(active(in) <= SD_VOICES, "fast retriggers stay bounded by the voice slots");
    marker_sample();
}

static void t_envelope(void) {
    sd_engine e; sd_init(&e); marker_sample(); sd_set_sample(&e, 0, &smp);
    sd_instance *in = &e.in[0];
    in->p.level = 1; in->p.attack = 0.1f; in->p.decay = 0.1f; in->p.hold = 0;
    sd_trigger(&e, 0); render(&e, 4800 * 3);
    float mid = (float)out[2 * 2400] / 1000.f, top = (float)out[2 * 4799] / 1000.f;
    CHECK(mid > 0.45f && mid < 0.55f && top > 0.98f, "linear attack: half way at 50 ms (%g), full at 100 ms (%g)", mid, top);
    CHECK(out[2 * 7200] > 1400 && out[2 * 7200] < 1600, "half way down the decay at 150 ms (part 2 = 3000): %d", out[2 * 7200]);
    CHECK(!in->v[0].active, "voice ends with the envelope");
    // slow attack applies to every slice
    sd_init(&e); sd_set_sample(&e, 0, &smp); in->p.level = 1; in->p.attack = 0.1f; in->p.slices = 4; in->p.slice = 2;
    sd_trigger(&e, 0); render(&e, 2400);
    CHECK(out[2 * 2399] > 4000 && out[2 * 2399] < 5000, "slice 2 (level 9000) fades in: half at 50 ms (%d)", out[2 * 2399]);
}

static void t_live_region(void) {
    // END moved below the playhead while playing: the voice fades out (no click), it does not play on
    sd_engine e; sd_init(&e); marker_sample(); sd_set_sample(&e, 0, &smp);
    sd_instance *in = &e.in[0];
    in->p.level = 1;
    sd_trigger(&e, 0); render(&e, N / 2);                 // half way through
    in->p.end = 0.25f;                                    // now behind the playhead
    render(&e, 200);
    CHECK(!active(in), "END moved behind the playhead: stopped within 200 frames");
    int worst = 0; for (int f = 1; f < 200; f++) { int d = abs(out[2 * f] - out[2 * f - 2]); if (d > worst) worst = d; }
    CHECK(worst < 9000 / SD_FADE * 2 + 50, "and faded (largest step %d)", worst);
    // END moved earlier but still ahead: it stops there
    sd_init(&e); sd_set_sample(&e, 0, &smp); in->p.level = 1;
    sd_trigger(&e, 0); render(&e, N / 8);
    in->p.end = 0.5f;
    render(&e, N / 2);
    CHECK(!active(in), "END moved earlier: the voice stops at the new end");
    // START moved past a reverse playhead: it stops
    sd_init(&e); sd_set_sample(&e, 0, &smp); in->p.level = 1; in->p.reverse = 1;
    sd_trigger(&e, 0); render(&e, N / 2);                 // reverse: now at about half
    in->p.start = 0.75f;
    render(&e, 200);
    CHECK(!active(in), "START moved past the reverse playhead: stopped");
    // looping: END moved behind the playhead wraps to start instead
    sd_init(&e); sd_set_sample(&e, 0, &smp); in->p.level = 1; in->p.loop = SD_LOOP_FWD;
    sd_trigger(&e, 0); render(&e, N / 2);
    in->p.end = 0.25f;
    render(&e, 100);
    CHECK(active(in) && (in->v[0].pos >> 32) < (uint64_t)(N / 4), "looping: wraps into the new region");
}

static void t_deterministic(void) {
    // the same hits give bit-identical output (what the browser and the module must reproduce)
    static int16_t a[2 * 20000], b[2 * 20000];
    for (int r = 0; r < 2; r++) {
        sd_engine e; sd_init(&e); marker_sample(); sd_set_sample(&e, 0, &smp); sd_set_sample(&e, 1, &smp);
        e.in[0].p.pitch = 7.3f; e.in[1].p.pitch = -5; e.in[1].p.reverse = 1; e.in[0].p.attack = 0.01f;
        sd_trigger(&e, 0); sd_trigger(&e, 1);
        sd_render(&e, r ? b : a, 20000);
    }
    CHECK(!memcmp(a, b, sizeof a), "repeatable");
}

int main(void) {
    t_exp2(); t_plays_and_ends(); t_fades(); t_pitch(); t_slices(); t_reverse_and_loops(); t_voices_and_choke(); t_retrigger(); t_envelope(); t_live_region(); t_deterministic();
    printf("engine: %s\n", fails ? "FAILED" : "all passed");
    return fails != 0;
}
