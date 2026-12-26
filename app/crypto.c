/* SPDX-License-Identifier: MPL-2.0 */
/* What the loop hub's answers are checked with (docs/LOOPHUB.md "Trust"): SHA-256 as the bytes arrive, and an Ed25519
 * signature over the request and that hash. The Ed25519 verify is TweetNaCl's (Bernstein, van Gastel, Janssen, Lange,
 * Schwabe, Smetsers: public domain), cut into steps so the main loop never waits on it: one double-and-add of a ladder a
 * step (~0.5 ms on the FM-1), 2 x 256 steps in all. SHA-512 and SHA-256 written from FIPS 180-4.
 * Part of app.c (the unity build); the host tests include it alone (tests/c/crypto_test.c). */

/* ------------------------------------------------------------------ SHA-256 --- */
typedef struct { uint32_t h[8]; uint64_t n; uint8_t b[64]; uint32_t used; } sha256_t;

static const uint32_t SHA256_K[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};

#define ROR32(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
static void sha256_block(sha256_t *s, const uint8_t *p)
{
    uint32_t w[64], a, b, c, d, e, f, g, h, t1, t2;
    int i;
    for (i = 0; i < 16; i++)
        w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (i = 16; i < 64; i++)
        w[i] = (ROR32(w[i - 2], 17) ^ ROR32(w[i - 2], 19) ^ (w[i - 2] >> 10)) + w[i - 7] +
               (ROR32(w[i - 15], 7) ^ ROR32(w[i - 15], 18) ^ (w[i - 15] >> 3)) + w[i - 16];
    a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4], f = s->h[5], g = s->h[6], h = s->h[7];
    for (i = 0; i < 64; i++) {
        t1 = h + (ROR32(e, 6) ^ ROR32(e, 11) ^ ROR32(e, 25)) + ((e & f) ^ (~e & g)) + SHA256_K[i] + w[i];
        t2 = (ROR32(a, 2) ^ ROR32(a, 13) ^ ROR32(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g, g = f, f = e, e = d + t1, d = c, c = b, b = a, a = t1 + t2;
    }
    s->h[0] += a, s->h[1] += b, s->h[2] += c, s->h[3] += d, s->h[4] += e, s->h[5] += f, s->h[6] += g, s->h[7] += h;
}
static void sha256_init(sha256_t *s)
{
    static const uint32_t H[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                                  0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
    memcpy(s->h, H, sizeof H);
    s->n = 0;
    s->used = 0;
}
static void sha256_add(sha256_t *s, const void *data, uint32_t n)
{
    const uint8_t *p = data;
    s->n += n;
    while (n) {
        uint32_t k = 64u - s->used < n ? 64u - s->used : n;
        memcpy(s->b + s->used, p, k);
        s->used += k, p += k, n -= k;
        if (s->used == 64u) { sha256_block(s, s->b); s->used = 0; }
    }
}
static void sha256_end(sha256_t *s, uint8_t out[32])
{
    uint64_t bits = s->n * 8u;
    uint8_t pad = 0x80, z = 0, len[8];
    int i;
    sha256_add(s, &pad, 1);
    while (s->used != 56u) sha256_add(s, &z, 1);
    for (i = 0; i < 8; i++) len[i] = (uint8_t)(bits >> (56 - 8 * i));
    sha256_add(s, len, 8);
    for (i = 0; i < 32; i++) out[i] = (uint8_t)(s->h[i / 4] >> (24 - 8 * (i % 4)));
}

/* ------------------------------------------------------------------ SHA-512 --- */
static const uint64_t SHA512_K[80] = {
    0x428a2f98d728ae22ull, 0x7137449123ef65cdull, 0xb5c0fbcfec4d3b2full, 0xe9b5dba58189dbbcull, 0x3956c25bf348b538ull,
    0x59f111f1b605d019ull, 0x923f82a4af194f9bull, 0xab1c5ed5da6d8118ull, 0xd807aa98a3030242ull, 0x12835b0145706fbeull,
    0x243185be4ee4b28cull, 0x550c7dc3d5ffb4e2ull, 0x72be5d74f27b896full, 0x80deb1fe3b1696b1ull, 0x9bdc06a725c71235ull,
    0xc19bf174cf692694ull, 0xe49b69c19ef14ad2ull, 0xefbe4786384f25e3ull, 0x0fc19dc68b8cd5b5ull, 0x240ca1cc77ac9c65ull,
    0x2de92c6f592b0275ull, 0x4a7484aa6ea6e483ull, 0x5cb0a9dcbd41fbd4ull, 0x76f988da831153b5ull, 0x983e5152ee66dfabull,
    0xa831c66d2db43210ull, 0xb00327c898fb213full, 0xbf597fc7beef0ee4ull, 0xc6e00bf33da88fc2ull, 0xd5a79147930aa725ull,
    0x06ca6351e003826full, 0x142929670a0e6e70ull, 0x27b70a8546d22ffcull, 0x2e1b21385c26c926ull, 0x4d2c6dfc5ac42aedull,
    0x53380d139d95b3dfull, 0x650a73548baf63deull, 0x766a0abb3c77b2a8ull, 0x81c2c92e47edaee6ull, 0x92722c851482353bull,
    0xa2bfe8a14cf10364ull, 0xa81a664bbc423001ull, 0xc24b8b70d0f89791ull, 0xc76c51a30654be30ull, 0xd192e819d6ef5218ull,
    0xd69906245565a910ull, 0xf40e35855771202aull, 0x106aa07032bbd1b8ull, 0x19a4c116b8d2d0c8ull, 0x1e376c085141ab53ull,
    0x2748774cdf8eeb99ull, 0x34b0bcb5e19b48a8ull, 0x391c0cb3c5c95a63ull, 0x4ed8aa4ae3418acbull, 0x5b9cca4f7763e373ull,
    0x682e6ff3d6b2b8a3ull, 0x748f82ee5defb2fcull, 0x78a5636f43172f60ull, 0x84c87814a1f0ab72ull, 0x8cc702081a6439ecull,
    0x90befffa23631e28ull, 0xa4506cebde82bde9ull, 0xbef9a3f7b2c67915ull, 0xc67178f2e372532bull, 0xca273eceea26619cull,
    0xd186b8c721c0c207ull, 0xeada7dd6cde0eb1eull, 0xf57d4f7fee6ed178ull, 0x06f067aa72176fbaull, 0x0a637dc5a2c898a6ull,
    0x113f9804bef90daeull, 0x1b710b35131c471bull, 0x28db77f523047d84ull, 0x32caab7b40c72493ull, 0x3c9ebe0a15c9bebcull,
    0x431d67c49c100d4cull, 0x4cc5d4becb3e42b6ull, 0x597f299cfc657e2aull, 0x5fcb6fab3ad6faecull, 0x6c44198c4a475817ull};

#define ROR64(x, n) (((x) >> (n)) | ((x) << (64 - (n))))
static void sha512_block(uint64_t st[8], const uint8_t *p)
{
    uint64_t w[16], a = st[0], b = st[1], c = st[2], d = st[3], e = st[4], f = st[5], g = st[6], h = st[7], t1, t2;
    int i, j;
    for (i = 0; i < 16; i++) {
        uint64_t v = 0;
        for (j = 0; j < 8; j++) v = v << 8 | p[8 * i + j];
        w[i] = v;
    }
    for (i = 0; i < 80; i++) {
        uint64_t wi;
        if (i < 16) wi = w[i];
        else {
            uint64_t s0 = ROR64(w[(i + 1) & 15], 1) ^ ROR64(w[(i + 1) & 15], 8) ^ (w[(i + 1) & 15] >> 7);
            uint64_t s1 = ROR64(w[(i + 14) & 15], 19) ^ ROR64(w[(i + 14) & 15], 61) ^ (w[(i + 14) & 15] >> 6);
            wi = w[i & 15] = w[i & 15] + s0 + w[(i + 9) & 15] + s1;
        }
        t1 = h + (ROR64(e, 14) ^ ROR64(e, 18) ^ ROR64(e, 41)) + ((e & f) ^ (~e & g)) + SHA512_K[i] + wi;
        t2 = (ROR64(a, 28) ^ ROR64(a, 34) ^ ROR64(a, 39)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g, g = f, f = e, e = d + t1, d = c, c = b, b = a, a = t1 + t2;
    }
    st[0] += a, st[1] += b, st[2] += c, st[3] += d, st[4] += e, st[5] += f, st[6] += g, st[7] += h;
}
/* SHA-512 of up to three pieces (R | A | M: the verify's), n bytes each */
static void sha512_3(uint8_t out[64], const uint8_t *a, uint32_t na, const uint8_t *b, uint32_t nb, const uint8_t *c, uint32_t nc)
{
    static const uint64_t H[8] = {0x6a09e667f3bcc908ull, 0xbb67ae8584caa73bull, 0x3c6ef372fe94f82bull, 0xa54ff53a5f1d36f1ull,
                                  0x510e527fade682d1ull, 0x9b05688c2b3e6c1full, 0x1f83d9abfb41bd6bull, 0x5be0cd19137e2179ull};
    uint64_t st[8];
    uint8_t blk[128];
    uint32_t used = 0, k, i;
    uint64_t total = (uint64_t)na + nb + nc;
    const uint8_t *src[3] = {a, b, c};
    uint32_t len[3] = {na, nb, nc};
    memcpy(st, H, sizeof H);
    for (k = 0; k < 3; k++)
        for (i = 0; i < len[k]; i++) {
            blk[used++] = src[k][i];
            if (used == 128u) { sha512_block(st, blk); used = 0; }
        }
    blk[used++] = 0x80;
    if (used > 112u) { memset(blk + used, 0, 128u - used); sha512_block(st, blk); used = 0; }
    memset(blk + used, 0, 128u - used);
    for (i = 0; i < 8; i++) blk[127 - i] = (uint8_t)((total << 3) >> (8 * i));
    blk[119] = (uint8_t)(total >> 61);
    sha512_block(st, blk);
    for (i = 0; i < 64; i++) out[i] = (uint8_t)(st[i / 8] >> (56 - 8 * (i % 8)));
}

/* ------------------------------------------------------------------ Ed25519 --- */
typedef int64_t gf[16];
static const gf gf0 = {0}, gf1 = {1},
    ED_D = {0x78a3, 0x1359, 0x4dca, 0x75eb, 0xd8ab, 0x4141, 0x0a4d, 0x0070, 0xe898, 0x7779, 0x4079, 0x8cc7, 0xfe73, 0x2b6f, 0x6cee, 0x5203},
    ED_D2 = {0xf159, 0x26b2, 0x9b94, 0xebd6, 0xb156, 0x8283, 0x149a, 0x00e0, 0xd130, 0xeef3, 0x80f2, 0x198e, 0xfce7, 0x56df, 0xd9dc, 0x2406},
    ED_X = {0xd51a, 0x8f25, 0x2d60, 0xc956, 0xa7b2, 0x9525, 0xc760, 0x692c, 0xdc5c, 0xfdd6, 0xe231, 0xc0a4, 0x53fe, 0xcd6e, 0x36d3, 0x2169},
    ED_Y = {0x6658, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666},
    ED_I = {0xa0b0, 0x4a0e, 0x1b27, 0xc4ee, 0xe478, 0xad2f, 0x1806, 0x2f43, 0xd7a7, 0x3dfb, 0x0099, 0x2b4d, 0xdf0b, 0x4fc1, 0x2480, 0x2b83};
static const uint8_t ED_L[32] = {0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14,
                                 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10};

/* the field's 64-bit products out of line: felucca-bsp docs/CPU.md (a 32x32->64 multiply inlined beside loads may leave
 * a register a bit off on the FM-1; in a function of its own the product is used at once) */
static int64_t __attribute__((noinline)) ed_mul(int64_t a, int64_t b) { return a * b; }
static void car25519(gf o)
{
    int i;
    int64_t c;
    for (i = 0; i < 16; i++) {
        o[i] += (int64_t)1 << 16;
        c = o[i] >> 16;
        o[(i + 1) * (i < 15)] += c - 1 + ed_mul(37 * (i == 15), c - 1);
        o[i] -= (int64_t)((uint64_t)c << 16);
    }
}
static void sel25519(gf p, gf q, int b)
{
    int64_t t, c = ~(b - 1);
    int i;
    for (i = 0; i < 16; i++) {
        t = c & (p[i] ^ q[i]);
        p[i] ^= t;
        q[i] ^= t;
    }
}
static void pack25519(uint8_t *o, const gf n)
{
    int i, j, b;
    gf m, t;
    memcpy(t, n, sizeof t);
    car25519(t);
    car25519(t);
    car25519(t);
    for (j = 0; j < 2; j++) {
        m[0] = t[0] - 0xffed;
        for (i = 1; i < 15; i++) {
            m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
            m[i - 1] &= 0xffff;
        }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        b = (int)((m[15] >> 16) & 1);
        m[14] &= 0xffff;
        sel25519(t, m, 1 - b);
    }
    for (i = 0; i < 16; i++) {
        o[2 * i] = (uint8_t)(t[i] & 0xff);
        o[2 * i + 1] = (uint8_t)(t[i] >> 8);
    }
}
static int vn32(const uint8_t *x, const uint8_t *y)          /* 0 = equal (constant time) */
{
    uint32_t i, d = 0;
    for (i = 0; i < 32; i++) d |= (uint32_t)(x[i] ^ y[i]);
    return (int)((1 & ((d - 1) >> 8)) - 1);
}
static int neq25519(const gf a, const gf b)
{
    uint8_t c[32], d[32];
    pack25519(c, a);
    pack25519(d, b);
    return vn32(c, d);
}
static uint8_t par25519(const gf a)
{
    uint8_t d[32];
    pack25519(d, a);
    return d[0] & 1;
}
static void unpack25519(gf o, const uint8_t *n)
{
    int i;
    for (i = 0; i < 16; i++) o[i] = n[2 * i] + ((int64_t)n[2 * i + 1] << 8);
    o[15] &= 0x7fff;
}
static void fA(gf o, const gf a, const gf b) { int i; for (i = 0; i < 16; i++) o[i] = a[i] + b[i]; }
static void fZ(gf o, const gf a, const gf b) { int i; for (i = 0; i < 16; i++) o[i] = a[i] - b[i]; }
static void __attribute__((noinline)) fM(gf o, const gf a, const gf b)
{
    int64_t t[31];
    int i, j;
    for (i = 0; i < 31; i++) t[i] = 0;
    for (i = 0; i < 16; i++)
        for (j = 0; j < 16; j++) t[i + j] += ed_mul(a[i], b[j]);
    for (i = 0; i < 15; i++) t[i] += ed_mul(38, t[i + 16]);
    for (i = 0; i < 16; i++) o[i] = t[i];
    car25519(o);
    car25519(o);
}
static void fS(gf o, const gf a) { fM(o, a, a); }
static void inv25519(gf o, const gf i)
{
    gf c;
    int a;
    memcpy(c, i, sizeof c);
    for (a = 253; a >= 0; a--) {
        fS(c, c);
        if (a != 2 && a != 4) fM(c, c, i);
    }
    memcpy(o, c, sizeof c);
}
static void pow2523(gf o, const gf i)
{
    gf c;
    int a;
    memcpy(c, i, sizeof c);
    for (a = 250; a >= 0; a--) {
        fS(c, c);
        if (a != 1) fM(c, c, i);
    }
    memcpy(o, c, sizeof c);
}
static void ed_add(gf p[4], gf q[4])
{
    gf a, b, c, d, t, e, f, g, h;
    fZ(a, p[1], p[0]);
    fZ(t, q[1], q[0]);
    fM(a, a, t);
    fA(b, p[0], p[1]);
    fA(t, q[0], q[1]);
    fM(b, b, t);
    fM(c, p[3], q[3]);
    fM(c, c, ED_D2);
    fM(d, p[2], q[2]);
    fA(d, d, d);
    fZ(e, b, a);
    fZ(f, d, c);
    fA(g, d, c);
    fA(h, b, a);
    fM(p[0], e, f);
    fM(p[1], h, g);
    fM(p[2], g, f);
    fM(p[3], e, h);
}
static void ed_cswap(gf p[4], gf q[4], uint8_t b)
{
    int i;
    for (i = 0; i < 4; i++) sel25519(p[i], q[i], b);
}
static void ed_pack(uint8_t *r, gf p[4])
{
    gf tx, ty, zi;
    inv25519(zi, p[2]);
    fM(tx, p[0], zi);
    fM(ty, p[1], zi);
    pack25519(r, ty);
    r[31] ^= (uint8_t)(par25519(tx) << 7);
}
static void modL(uint8_t *r, int64_t x[64])
{
    int64_t carry;
    int i, j;
    for (i = 63; i >= 32; --i) {
        carry = 0;
        for (j = i - 32; j < i - 12; ++j) {
            x[j] += carry - ed_mul(16 * x[i], ED_L[j - (i - 32)]);
            carry = (x[j] + 128) >> 8;
            x[j] -= (int64_t)((uint64_t)carry << 8);
        }
        x[j] += carry;
        x[i] = 0;
    }
    carry = 0;
    for (j = 0; j < 32; j++) {
        x[j] += carry - ed_mul(x[31] >> 4, ED_L[j]);
        carry = x[j] >> 8;
        x[j] &= 255;
    }
    for (j = 0; j < 32; j++) x[j] -= ed_mul(carry, ED_L[j]);
    for (i = 0; i < 32; i++) {
        x[i + 1] += x[i] >> 8;
        r[i] = (uint8_t)(x[i] & 255);
    }
}
static int unpackneg(gf r[4], const uint8_t p[32])
{
    gf t, chk, num, den, den2, den4, den6;
    memcpy(r[2], gf1, sizeof(gf));
    unpack25519(r[1], p);
    fS(num, r[1]);
    fM(den, num, ED_D);
    fZ(num, num, r[2]);
    fA(den, r[2], den);
    fS(den2, den);
    fS(den4, den2);
    fM(den6, den4, den2);
    fM(t, den6, num);
    fM(t, t, den);
    pow2523(t, t);
    fM(t, t, num);
    fM(t, t, den);
    fM(t, t, den);
    fM(r[0], t, den);
    fS(chk, r[0]);
    fM(chk, chk, den);
    if (neq25519(chk, num)) fM(r[0], r[0], ED_I);
    fS(chk, r[0]);
    fM(chk, chk, den);
    if (neq25519(chk, num)) return -1;
    if (par25519(r[0]) == (p[31] >> 7)) fZ(r[0], gf0, r[0]);
    fM(r[3], r[0], r[1]);
    return 0;
}

/* the verify, a step at a time: ed_verify_begin, then ed_verify_step until it is not 0 (1 good, -1 bad) */
typedef struct {
    gf p[4], q[4], b[4], bq[4];          /* h*A (p, q: the ladder), s*B (b, bq) */
    uint8_t h[32], s[32], r[32];
    int16_t bit;                         /* the ladder's bit: 255..0 for h*A, then 255..0 for s*B */
    int8_t phase, result;                /* 0 h*A, 1 s*B, 2 done */
} ed_verify_t;

static int ed_verify_begin(ed_verify_t *v, const uint8_t sig[64], const uint8_t pk[32], const uint8_t *m, uint32_t n)
{
    uint8_t hh[64];
    int64_t x[64];
    int i;
    memset(v, 0, sizeof *v);
    v->result = -1;
    v->phase = 2;
    if (sig[63] & 0xE0u) return -1;      /* s >= 2^253: never one a signer makes */
    if (unpackneg(v->q, pk)) return -1;
    sha512_3(hh, sig, 32, pk, 32, m, n);
    for (i = 0; i < 64; i++) x[i] = hh[i];
    modL(v->h, x);
    memcpy(v->s, sig + 32, 32);
    memcpy(v->r, sig, 32);
    memcpy(v->p[0], gf0, sizeof(gf));    /* p = the neutral point, the ladder's start */
    memcpy(v->p[1], gf1, sizeof(gf));
    memcpy(v->p[2], gf1, sizeof(gf));
    memcpy(v->p[3], gf0, sizeof(gf));
    v->bit = 255;
    v->phase = 0;
    v->result = 0;
    return 0;
}
static int ed_verify_step(ed_verify_t *v)
{
    gf *p, *q;
    const uint8_t *s;
    uint8_t b;
    if (v->phase >= 2) return v->result;
    p = v->phase == 0 ? v->p : v->b;
    q = v->phase == 0 ? v->q : v->bq;
    s = v->phase == 0 ? v->h : v->s;
    b = (uint8_t)((s[v->bit / 8] >> (v->bit & 7)) & 1);
    ed_cswap(p, q, b);
    ed_add(q, p);
    ed_add(p, p);
    ed_cswap(p, q, b);
    if (--v->bit >= 0) return 0;
    if (v->phase == 0) {                 /* on to s*B: the base point B into bq, the neutral point into b */
        memcpy(v->bq[0], ED_X, sizeof(gf));
        memcpy(v->bq[1], ED_Y, sizeof(gf));
        memcpy(v->bq[2], gf1, sizeof(gf));
        fM(v->bq[3], ED_X, ED_Y);
        memcpy(v->b[0], gf0, sizeof(gf));
        memcpy(v->b[1], gf1, sizeof(gf));
        memcpy(v->b[2], gf1, sizeof(gf));
        memcpy(v->b[3], gf0, sizeof(gf));
        v->bit = 255;
        v->phase = 1;
        return 0;
    }
    {                                    /* R' = h*(-A) + s*B, packed: R' == R */
        uint8_t t[32];
        ed_add(v->p, v->b);
        ed_pack(t, v->p);
        v->result = vn32(v->r, t) == 0 ? 1 : -1;
        v->phase = 2;
        return v->result;
    }
}
