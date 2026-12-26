// IMA ADPCM with checkpoints (engine/ima.h): the encoder the tools use (the same steps), random access
// equal to a straight decode, and the engine playing an IMA sample exactly as it plays the PCM that
// sample decodes to (every scenario of the golden test: slices, reverse, ping-pong, pitch, rolls).
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "../engine/engine.h"

#define LEN 30011                       // not a multiple of the block
static int16_t pcm[LEN], dec[LEN], tmp[LEN];
static uint8_t nib[(LEN + 1) / 2], ckpt[4 * (LEN / SD_IMA_BLOCK + 1)];
static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); fails++; } } while (0)

// the reference encoder (tools/sdpack.py does the same): the nibble that lands nearest, checkpoints
// taken before each block's first sample
static void encode(const int16_t *x, uint32_t n) {
    int pred = 0, index = 0;
    memset(nib, 0, sizeof nib);
    for (uint32_t i = 0; i < n; i++) {
        if (i % SD_IMA_BLOCK == 0) {
            uint8_t *c = ckpt + 4 * (i / SD_IMA_BLOCK);
            c[0] = (uint8_t)(pred & 255); c[1] = (uint8_t)((pred >> 8) & 255); c[2] = (uint8_t)index; c[3] = 0;
        }
        unsigned code = 0;                           // the nibble whose result lands nearest
        int best = 1 << 30;
        for (unsigned n = 0; n < 16; n++) {
            int p = pred, ix = index, d = sd_ima_step(&p, &ix, n) - x[i];
            if (d < 0) d = -d;
            if (d < best) { best = d; code = n; }
        }
        sd_ima_step(&pred, &index, code);
        nib[i >> 1] |= (uint8_t)(code << (4 * (i & 1)));
    }
}

int main(void) {
    uint32_t r = 99;
    float lp = 0;
    for (int i = 0; i < LEN; i++) {                // drum-like hits: a falling tone + low-passed noise
        r = r * 1664525u + 1013904223u;
        int h = i % 3750;                          // a hit every 3750 samples
        float env = 1.0f - (float)h / 3750.0f, ph = (float)h * (0.02f + 0.03f * env);
        float tone = sd_fx_sin_q((ph - 4.0f * (float)(int)(ph * 0.25f)) - 1.0f);   // sin, from the engine
        float noise = (float)(int)(r >> 16 & 0xFFFF) / 32768.0f - 1.0f;
        lp += (noise - lp) * 0.3f;
        pcm[i] = (int16_t)((0.7f * tone + 0.6f * lp) * env * env * env * 30000.0f);
    }
    encode(pcm, LEN);
    sd_ima_decode(nib, ckpt, LEN, 0, LEN, dec);
    // quality: greedy IMA gets ~39 dB on a sine, ~21 on low-passed noise, ~16 on white noise (the
    // same encoder in Python); hits from silence are its weak spot. This signal: over 14 dB (25:1)
    double e = 0, s = 0;
    for (int i = 0; i < LEN; i++) { double d = dec[i] - pcm[i]; e += d * d; s += (double)pcm[i] * pcm[i]; }
    CHECK(e * 25.0 < s, "IMA signal to error %.1f : 1", s / e);
    printf("  ima: signal to error %.0f : 1\n", s / e);
    // random access = straight decode
    for (int k = 0; k < 2000; k++) {
        r = r * 1664525u + 1013904223u;
        uint32_t from = r % LEN, n = 1 + (r >> 20) % 300;
        if (from + n > LEN) n = LEN - from;
        sd_ima_decode(nib, ckpt, LEN, from, n, tmp);
        CHECK(!memcmp(tmp, dec + from, 2 * n), "decode from %u", from);
    }
    sd_ima_cache c = {0};
    for (int k = 0; k < 20000; k++) {
        r = r * 1664525u + 1013904223u;
        uint32_t i = k < 10000 ? r % LEN : (uint32_t)(LEN - 1 - (k - 10000) * 3 % LEN);   // random, then backwards
        int16_t a, b;
        sd_ima_pair(nib, ckpt, LEN, &c, i, &a, &b);
        CHECK(a == dec[i] && b == dec[i + 1 < LEN ? i + 1 : i], "pair at %u", i);
        if (fails > 5) break;
    }
    // the engine: IMA = the PCM it decodes to, bit for bit, in every mode
    static sd_engine e1, e2;
    static int16_t o1[2 * 512], o2[2 * 512];
    sd_sample sp = {dec, LEN, 48000, SD_FMT_PCM16, 0, 0}, si = {0, LEN, 48000, SD_FMT_IMA4, nib, ckpt};
    for (int mode = 0; mode < 6; mode++) {
        sd_init(&e1); sd_init(&e2);
        for (int in = 0; in < SD_INSTANCES; in++) {
            sd_params *p1 = &e1.in[in].p, *p2 = &e2.in[in].p;
            sd_defaults(p1);
            if (mode == 1) { p1->slices = 8; p1->order = SD_ORDER_RND; }
            if (mode == 2) { p1->reverse = 1; p1->loop = SD_LOOP_FWD; p1->pitch = -5; }
            if (mode == 3) { p1->loop = SD_LOOP_PINGPONG; p1->start = 0.31f; p1->end = 0.47f; p1->pitch = 12; }
            if (mode == 4) { p1->slices = 6; p1->order = SD_ORDER_FWD; p1->rpt = 5; p1->len_div = 4; p1->vary = 0.6f; p1->chance = 1; }
            if (mode == 5) { p1->pitch = 3.3f; p1->fine = -41; }
            *p2 = *p1;
            sd_set_sample(&e1, in, &sp); sd_set_sample(&e2, in, &si);
        }
        for (int blk = 0; blk < 200; blk++) {
            if (blk % 7 == 0) { sd_trigger(&e1, 0); sd_trigger(&e2, 0); }
            if (blk % 11 == 0) { sd_gate(&e1, 1, 1); sd_gate(&e2, 1, 1); }
            if (blk % 11 == 6) { sd_gate(&e1, 1, 0); sd_gate(&e2, 1, 0); }
            sd_render(&e1, o1, 512); sd_render(&e2, o2, 512);
            if (memcmp(o1, o2, sizeof o1)) { CHECK(0, "engine mode %d block %d: IMA != PCM", mode, blk); break; }
        }
    }
    printf(fails ? "ima: %d failed\n" : "ima: all passed\n", fails);
    return fails != 0;
}
