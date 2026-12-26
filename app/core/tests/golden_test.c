// Golden renders: the engine's output for a set of scenarios, hashed (FNV-1a over the int16 frames).
// The hashes in GOLDEN were recorded with the engine as imported from Sample Drum (e2e4dad). With the
// default configuration (SD_RATE 48000, PCM16 samples) every change to the shared core must keep them:
// that is what lets Sample Drum take the core back unchanged in sound.
//   build/golden_test         check
//   build/golden_test print   print the hashes (to record new ones, on purpose)
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stddef.h>
#include "../engine/engine.h"

#define LEN 48000
static int16_t wave[LEN];
static int16_t out[2 * 4096];
static float mem[1 << 20];

static void make_wave(void) {
    uint32_t r = 12345;
    for (int i = 0; i < LEN; i++) {
        r = r * 1664525u + 1013904223u;
        int beat = i % 6000;                                  // 8 "hits": a decaying tone + noise
        float env = 1.0f - (float)beat / 6000.0f;
        float tone = (float)((i * 7) % 200) / 100.0f - 1.0f;  // a saw
        float noise = (float)(int32_t)(r >> 16 & 0xFFFF) / 32768.0f - 1.0f;
        float x = (0.6f * tone + 0.4f * noise) * env * env;
        wave[i] = (int16_t)(x * 30000.0f);
    }
}

static uint32_t fnv(uint32_t h, const int16_t *p, int n) {
    const uint8_t *b = (const uint8_t *)p;
    for (int i = 0; i < 2 * n; i++) { h ^= b[i]; h *= 16777619u; }
    return h;
}

typedef void (*setup_fn)(sd_engine *e, sd_params *p);
static void s_plain(sd_engine *e, sd_params *p) { (void)e; (void)p; }
static void s_slices(sd_engine *e, sd_params *p) { (void)e; p->slices = 8; p->order = SD_ORDER_FWD; }
static void s_pitch(sd_engine *e, sd_params *p) { (void)e; p->pitch = 7.0f; p->fine = 33.0f; p->slices = 4; p->order = SD_ORDER_RND; }
static void s_reverse(sd_engine *e, sd_params *p) { (void)e; p->reverse = 1; p->loop = SD_LOOP_PINGPONG; p->start = 0.2f; p->end = 0.7f; }
static void s_roll(sd_engine *e, sd_params *p) { (void)e; p->slices = 8; p->order = SD_ORDER_FWD; p->rpt = 4; p->len_div = 3; p->vary = -0.5f; p->chance = 1.0f; }
static void s_env(sd_engine *e, sd_params *p) { (void)e; p->attack = 0.01f; p->hold = 0.02f; p->decay = 0.1f; p->acurve = 0.5f; p->dcurve = -0.5f; p->loop = SD_LOOP_FWD; }
static void s_fx(sd_engine *e, sd_params *p) {
    sd_attach_memory(e, mem, sizeof mem / sizeof mem[0]);
    p->drive_on = 1; p->drive = 0.7f; p->fold_on = 1; p->fold = 0.4f; p->crush_on = 1; p->crush_bits = 6.0f;
    p->delay_on = 1; p->delay_ms = 180.0f; p->delay_fb = 0.5f; p->reverb_on = 1; p->rv_size = 0.7f; p->rv_mix = 0.4f;
}
static void s_seq(sd_engine *e, sd_params *p) {
    (void)e; p->slices = 8; p->order = SD_ORDER_SEQ; p->seq_len = 8;
    for (int i = 0; i < 8; i++) p->seq[i] = (i * 3) % 8;
    p->seq[5] = SD_SEQ_REST; p->seq[7] = SD_SEQ_ALL;
}

static const struct { const char *name; setup_fn fn; } SCEN[] = {
    {"plain", s_plain}, {"slices", s_slices}, {"pitch", s_pitch}, {"reverse", s_reverse},
    {"roll", s_roll}, {"env", s_env}, {"fx", s_fx}, {"seq", s_seq},
};
#define NS (int)(sizeof SCEN / sizeof SCEN[0])

static const uint32_t GOLDEN[NS] = {
    0xc4c1b5a2u, 0x15a28f39u, 0x14b8429fu, 0xc0add109u,
    0xb92889abu, 0x1b7aca6eu, 0x4f2d2cb7u, 0xb1a889deu,
};

static sd_engine eng;

static uint32_t run(int k) {
    sd_sample s = {0};
    s.data = wave; s.len = LEN; s.rate = 48000;
    memset(&eng, 0, sizeof eng);
    sd_init(&eng);
    for (int i = 0; i < SD_INSTANCES; i++) {
        sd_defaults(&eng.in[i].p);
        SCEN[k].fn(&eng, &eng.in[i].p);
        sd_sanitize(&eng.in[i].p);
        sd_set_sample(&eng, i, &s);
    }
    uint32_t h = 2166136261u;
    for (int blk = 0; blk < 96; blk++) {                 // 96 x 1000 frames = 2 s
        if (blk % 6 == 0) sd_trigger(&eng, 0);           // instance 1: a hit every 125 ms
        if (blk % 9 == 0) sd_gate(&eng, 1, 1);           // instance 2: gates
        if (blk % 9 == 4) sd_gate(&eng, 1, 0);
        sd_render(&eng, out, 1000);
        h = fnv(h, out, 1000);
    }
    return h;
}

int main(int argc, char **argv) {
    int print = argc > 1 && !strcmp(argv[1], "print"), bad = 0;
    make_wave();
    for (int k = 0; k < NS; k++) {
        uint32_t h = run(k);
        if (print) printf("    0x%08xu, /* %s */\n", h, SCEN[k].name);
        else if (h != GOLDEN[k]) { printf("golden %s: 0x%08x, recorded 0x%08x\n", SCEN[k].name, h, GOLDEN[k]); bad++; }
    }
    if (!print) printf(bad ? "golden: %d changed\n" : "golden: all %d identical\n", bad ? bad : NS);
    return bad != 0;
}
