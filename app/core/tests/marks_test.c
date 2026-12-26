// SLOPLER's configuration (build: -DSD_RATE=44100 -DSD_INSTANCES=1 -DSD_IMA=1 -DSD_MARKS=1): slices at
// chosen points, a hit on a given slice (a key), and the WHOLE playhead crossing the marks where they are.
#include <stdio.h>
#include <string.h>
#include "../engine/engine.h"

#if !SD_MARKS || SD_INSTANCES != 1
#error "build marks_test with -DSD_MARKS=1 -DSD_INSTANCES=1"
#endif

#define N 44100
static int16_t data[N];
static int16_t out[2 * 64];
static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); fails++; } } while (0)
static sd_engine e;

static uint32_t active_lo(void) {             // the newest voice's region start, in samples
    uint32_t best = 0xFFFFFFFFu, age = 0xFFFFFFFFu;
    for (int v = 0; v < SD_VOICES; v++) {
        const sd_voice *vo = &e.in[0].v[v];
        if (vo->active && !vo->fade_out && vo->age < age) { age = vo->age; best = (uint32_t)(vo->lo >> 32); }
    }
    return best;
}

int main(void) {
    for (int i = 0; i < N; i++) data[i] = (int16_t)(8000 + (i % 100));
    sd_sample s = {data, N, 44100, SD_FMT_PCM16, 0, 0};
    sd_init(&e);
    sd_params *p = &e.in[0].p;
    sd_defaults(p);
    p->slices = 5; p->marked = 1;
    const float m[5] = {0, 0.1f, 0.15f, 0.5f, 0.9f};
    for (int k = 0; k < 5; k++) p->mark[k] = m[k];
    sd_sanitize(p);
    sd_set_sample(&e, 0, &s);
    // regions
    for (int k = 0; k < 5; k++) {
        float lo, hi;
        sd_slice_region(p, k, &lo, &hi);
        CHECK(lo == m[k] && hi == (k < 4 ? m[k + 1] : 1.0f), "region %d: %f..%f", k, lo, hi);
    }
    // crop: marks are fractions of start..end
    p->start = 0.2f; p->end = 0.6f;
    { float lo, hi; sd_slice_region(p, 3, &lo, &hi); CHECK(lo > 0.3999f && lo < 0.4001f && hi > 0.5599f && hi < 0.5601f, "crop region 3: %f..%f", lo, hi); }
    p->start = 0; p->end = 1;
    // a key per slice: whatever ORDER says, the voice plays that slice
    p->order = SD_ORDER_FWD;
    for (int k = 4; k >= 0; k--) {
        sd_trigger_slice(&e, 0, k, 0, 1.0f, 0.0f);
        sd_render(&e, out, 64);
        uint32_t want = (uint32_t)(m[k] * (float)N);
        uint32_t got = active_lo();
        CHECK(got + 1 >= want && got <= want + 1, "key %d: starts at %u, want %u", k, got, want);
        CHECK(e.hit_slice[0] == k, "key %d: hit_slice %d", k, e.hit_slice[0]);
    }
    // sanitize: damaged marks come back rising and in range
    p->mark[2] = 7.0f; p->mark[3] = -1.0f; p->mark[4] = 0.0f / 0.0f;
    sd_sanitize(p);
    for (int k = 1; k < SD_MAX_SLICES; k++) CHECK(p->mark[k] >= p->mark[k - 1] && p->mark[k] <= 1.0f, "sanitize mark %d = %f", k, p->mark[k]);
    for (int k = 0; k < 5; k++) p->mark[k] = m[k];
    // WHOLE (key = slices): the playhead enters each slice at its mark, a frame at a time
    sd_init(&e); sd_defaults(p);
    p->slices = 5; p->marked = 1;
    for (int k = 0; k < 5; k++) p->mark[k] = m[k];
    sd_set_sample(&e, 0, &s);
    sd_trigger_slice(&e, 0, 5, 1, 1.0f, 0.0f);
    int seen = 0;
    uint32_t entered[5] = {0};
    for (int f = 0; f < N - 100; f++) {
        sd_render(&e, out, 1);
        int k = e.in[0].last_main_slice;
        if (k >= 0 && k < 5 && !(seen >> k & 1)) { seen |= 1 << k; entered[k] = (uint32_t)f; }
    }
    CHECK(seen == 31, "WHOLE: slices entered 0x%x", seen);
    for (int k = 1; k < 5; k++) {
        uint32_t want = (uint32_t)(m[k] * (float)N);
        CHECK(entered[k] + 2 >= want && entered[k] <= want + 2, "WHOLE: slice %d entered at %u, mark at %u", k, entered[k], want);
    }
    // velocity scales the hit; semitones transpose it (an octave up: the slice ends in half the frames)
    {
        static int16_t o[2 * 4096];
        float peak[2];
        for (int t = 0; t < 2; t++) {
            sd_init(&e); sd_defaults(p); p->slices = 5; p->marked = 1;
            for (int k = 0; k < 5; k++) p->mark[k] = m[k];
            sd_set_sample(&e, 0, &s);
            sd_trigger_slice(&e, 0, 1, 0, t ? 0.25f : 1.0f, 0.0f);
            sd_render(&e, o, 4096);
            peak[t] = 0;
            for (int i = 0; i < 4096; i++) { float a = o[2 * i] < 0 ? -(float)o[2 * i] : (float)o[2 * i]; if (a > peak[t]) peak[t] = a; }
        }
        CHECK(peak[0] > 1000 && peak[1] > 0.24f * peak[0] && peak[1] < 0.26f * peak[0], "velocity 0.25: peak %f of %f", peak[1], peak[0]);
        int len[2];
        for (int t = 0; t < 2; t++) {
            sd_init(&e); sd_defaults(p); p->slices = 5; p->marked = 1;
            for (int k = 0; k < 5; k++) p->mark[k] = m[k];
            sd_set_sample(&e, 0, &s);
            sd_trigger_slice(&e, 0, 1, 0, 1.0f, t ? 12.0f : 0.0f);
            len[t] = 0;
            for (int f = 0; f < 8000; f++) { sd_render(&e, o, 1); if (o[0]) len[t] = f; }
        }
        int want = (int)((m[2] - m[1]) * (float)N);
        CHECK(len[0] > want - 10 && len[0] < want + 10, "slice 1 sounds %d frames, want %d", len[0], want);
        CHECK(len[1] > want / 2 - 10 && len[1] < want / 2 + 10, "an octave up: %d frames, want %d", len[1], want / 2);
    }
    // tags: a key's voices let go, another key's ring on
    {
        sd_init(&e); sd_defaults(p); p->slices = 5; p->marked = 1; p->voices = 2; p->loop = SD_LOOP_FWD;
        for (int k = 0; k < 5; k++) p->mark[k] = m[k];
        sd_set_sample(&e, 0, &s);
        sd_set_tag(&e, 0, 7); sd_trigger_slice(&e, 0, 1, 0, 1.0f, 0.0f);
        sd_set_tag(&e, 0, 9); sd_trigger_slice(&e, 0, 3, 0, 1.0f, 0.0f);
        sd_render(&e, out, 64);
        sd_release_tag(&e, 0, 7);
        for (int f = 0; f < 10; f++) sd_render(&e, out, 64);
        int on7 = 0, on9 = 0;
        for (int v = 0; v < SD_VOICES; v++) if (e.in[0].v[v].active) { on7 += e.in[0].v[v].tag == 7; on9 += e.in[0].v[v].tag == 9; }
        CHECK(on7 == 0 && on9 == 1, "tags: key 7 voices %d (want 0), key 9 voices %d (want 1)", on7, on9);
    }
    printf(fails ? "marks: %d failed\n" : "marks: all passed\n", fails);
    return fails != 0;
}
