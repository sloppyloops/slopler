// SD_SEND_BUS (SLOPLER's four parts): pan, the mix = the parts summed, the sends into one delay and one reverb.
// Build: -DSD_SEND_BUS=1 -DSD_INSTANCES=4 (and the FM-1's other settings).
#include <stdio.h>
#include <string.h>
#include "../engine/engine.h"
#if !SD_SEND_BUS || SD_INSTANCES != 4
#error "build bus_test with -DSD_SEND_BUS=1 -DSD_INSTANCES=4"
#endif
#define N 8000
static int16_t data[4][N];
static float mem[1 << 18];
static sd_engine e;
static int16_t out[2 * 512];
static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); fails++; } } while (0)

static void setup(void) {
    memset(&e, 0, sizeof e);
    sd_init(&e);
    for (int k = 0; k < 4; k++) {
        static sd_sample s[4];
        s[k] = (sd_sample){0};
        s[k].data = data[k]; s[k].len = N; s[k].rate = SD_RATE;
        sd_defaults(&e.in[k].p);
        e.in[k].p.level = 0.2f;              // four at once stay under full scale
        sd_set_sample(&e, k, &s[k]);
    }
}
static float peak(int ch, int frames) { float m = 0; for (int i = 0; i < frames; i++) { float a = out[2 * i + ch]; a = a < 0 ? -a : a; if (a > m) m = a; } return m; }

int main(void) {
    for (int k = 0; k < 4; k++) for (int i = 0; i < N; i++) data[k][i] = (int16_t)(((i * (k + 3)) % 200 - 100) * 200 * (N - i) / N);
    // pan: part 0 hard left
    setup();
    e.in[0].p.pan = -1.0f;
    sd_trigger_slice(&e, 0, 0, 0, 1.0f, 0.0f);
    sd_render(&e, out, 512);
    CHECK(peak(0, 512) > 1000 && peak(1, 512) == 0, "pan left: L %f R %f", peak(0, 512), peak(1, 512));
    // the mix is the parts summed (no sends): each alone, then all together
    static int32_t sum[2 * 2048];
    memset(sum, 0, sizeof sum);
    for (int k = 0; k < 4; k++) {
        setup();
        sd_trigger_slice(&e, k, 0, 0, 1.0f, 0.0f);
        for (int b = 0; b < 4; b++) { sd_render(&e, out, 512); for (int i = 0; i < 1024; i++) sum[b * 1024 + i] += out[i]; }
    }
    setup();
    for (int k = 0; k < 4; k++) sd_trigger_slice(&e, k, 0, 0, 1.0f, 0.0f);
    int worst = 0;
    for (int b = 0; b < 4; b++) {
        sd_render(&e, out, 512);
        for (int i = 0; i < 1024; i++) { int d = out[i] - sum[b * 1024 + i]; d = d < 0 ? -d : d; if (d > worst) worst = d; }
    }
    CHECK(worst <= 3, "mix = sum of the parts: off by %d", worst);
    // the reverb send: a tail after the sample's end; with the send at 0, silence
    for (int t = 0; t < 2; t++) {
        setup();
        CHECK(sd_attach_memory(&e, mem, sizeof mem / sizeof mem[0]), "bus memory");
        e.bus_p.rv_size = 0.8f;
        e.in[1].p.send_rv = t ? 0.0f : 1.0f;
        sd_trigger_slice(&e, 1, 0, 0, 1.0f, 0.0f);
        for (int b = 0; b < 20; b++) sd_render(&e, out, 512);   // past the sample's end (8000 frames)
        float tail = peak(0, 512);
        if (t == 0) CHECK(tail > 50, "reverb send: no tail (%f)", tail);
        else CHECK(tail == 0, "no send: tail %f", tail);
    }
    // the delay send: an echo after the delay time
    setup();
    sd_attach_memory(&e, mem, sizeof mem / sizeof mem[0]);
    e.bus_p.delay_ms = 300.0f; e.bus_p.delay_fb = 0.0f;
    e.in[2].p.send_dly = 1.0f; e.in[2].p.level = 1.0f;
    e.in[2].p.end = 0.05f;                                  // a 400-frame blip
    for (int b = 0; b < 60; b++) sd_render(&e, out, 512);   // the delay time glides from its default first
    sd_trigger_slice(&e, 2, 0, 0, 1.0f, 0.0f);
    int first = -1;
    for (int b = 0; b < 40 && first < 0; b++) {
        sd_render(&e, out, 512);
        for (int i = 0; i < 512; i++) if (b * 512 + i > 2000 && (out[2 * i] > 200 || out[2 * i] < -200)) { first = b * 512 + i; break; }
    }
    int want = (int)(0.3f * SD_RATE);
    CHECK(first > want - 400 && first < want + 400, "delay: echo at %d, want ~%d", first, want);
    // two shares (two cores: parts 0-1 and 2-3, each into its own mix, then added) = one render, within a bit
    {
        static sd_engine e2;
        static sd_mix other;
        static int16_t o1[2 * 256], o2[2 * 256];
        int worst2 = 0;
        setup();
        sd_attach_memory(&e, mem, sizeof mem / sizeof mem[0]);
        for (int k = 0; k < 4; k++) { e.in[k].p.send_rv = 0.3f; e.in[k].p.send_dly = 0.2f; e.in[k].p.pan = -0.6f + 0.4f * (float)k; }
        e2 = e;
        static float mem2[1 << 18];
        sd_attach_memory(&e2, mem2, sizeof mem2 / sizeof mem2[0]);
        for (int k = 0; k < 4; k++) { sd_trigger_slice(&e, k, 0, 0, 0.8f, 0.0f); sd_trigger_slice(&e2, k, 0, 0, 0.8f, 0.0f); }
        for (int b = 0; b < 30; b++) {
            sd_render(&e, o1, 256);
            sd_mix_clear(&e2.mix, 256); sd_mix_clear(&other, 256);
            sd_render_parts(&e2, 0, 2, 256, &e2.mix);
            sd_render_parts(&e2, 2, 2, 256, &other);
            sd_bus_mix(&e2, o2, 256, &other);
            for (int i = 0; i < 512; i++) { int d = o1[i] - o2[i]; d = d < 0 ? -d : d; if (d > worst2) worst2 = d; }
        }
        CHECK(worst2 <= 1, "two shares vs one render: off by %d", worst2);
    }
    printf(fails ? "bus: %d failed\n" : "bus: all passed\n", fails);
    return fails != 0;
}
