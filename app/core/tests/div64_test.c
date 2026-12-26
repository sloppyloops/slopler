// The engine's own 64-bit division, remainder and float conversion (no compiler runtime on the FM-1) against the
// host's, on random and edge values.
#include <stdio.h>
#include "../engine/engine.c"
int main(void) {
    uint64_t x = 88172645463325252ull;
    int bad = 0;
    for (int i = 0; i < 2000000 && bad < 5; i++) {
        x ^= x << 13; x ^= x >> 7; x ^= x << 17;
        uint64_t n = x, d = (x * 2654435761u) >> (i % 64);
        if (i % 3 == 0) n >>= (i % 40);
        if (!d) d = 1;
        if (udiv64(n, d) != n / d || umod64(n, d) != n % d) { printf("div64 %llu / %llu\n", (unsigned long long)n, (unsigned long long)d); bad++; }
        float f = (float)(x >> (i % 64)) * (i % 7 == 0 ? 0.37f : 1.0f);
        if (f < 18446744073709551616.0f && f2u64(f) != (uint64_t)f) { printf("f2u64 %f\n", (double)f); bad++; }
    }
    uint64_t edge[] = {0, 1, 2, 0xFFFFFFFFull, 0x100000000ull, 0xFFFFFFFFFFFFFFFFull, 1ull << 63};
    for (int a = 0; a < 7; a++) for (int b = 1; b < 7; b++)
        if (udiv64(edge[a], edge[b]) != edge[a] / edge[b] || umod64(edge[a], edge[b]) != edge[a] % edge[b]) { printf("edge %d %d\n", a, b); bad++; }
    printf(bad ? "div64: %d failed\n" : "div64: all passed\n", bad);
    return bad != 0;
}
