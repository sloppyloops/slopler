/* SPDX-License-Identifier: MPL-2.0 */
/* Kits (docs/KIT.md): a SLK1 kit read in place, from a bank in the flash's data area or the demo compiled in.
 * Nothing is copied: the engine reads each sample's ADPCM nibbles and checkpoints where they lie (XIP).
 * Part of app.c (the unity build). */

#define KIT_MAX 8
#define KIT_HEADER 1024u
#define KIT_ENTRY 120u
#define KIT_OVERVIEW 240

typedef struct {
    sd_sample s;                         /* the engine's view: IMA, in place */
    const int8_t *ov;                    /* 240 (min, max) pairs, the sample from start to end */
    uint8_t nslices, root, loop;
    float mark[SD_MAX_SLICES];           /* slice starts, 0..1 of the sample (the kit's own cuts) */
    char name[17];
} kit_sample_t;

typedef struct {
    const uint8_t *base;
    uint32_t size;
    uint8_t src, n;                      /* KIT_SRC_*, samples */
    float bpm;                           /* 0: not known */
    uint8_t hub;                         /* from the loop hub (header byte 47 bit 0): its bpm exact, x100 at 48 */
    char name[25];
    kit_sample_t smp[KIT_MAX];
} kit_t;

enum { KIT_SRC_DEMO, KIT_SRC_BANK0, KIT_SRC_BANK1, KIT_NSRC };
static const char *const KIT_SRC_NAME[KIT_NSRC] = {"DEMO", "BANK A", "BANK B"};

static uint32_t kit_rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t kit_rd16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }

/* CRC-32 (zlib's), a nibble at a time: a 64-byte table, ~10 ms for a full bank at boot */
static uint32_t crc32_more(uint32_t c, const uint8_t *p, uint32_t n)
{
    static const uint32_t T[16] = {0x00000000u, 0x1DB71064u, 0x3B6E20C8u, 0x26D930ACu, 0x76DC4190u, 0x6B6B51F4u,
                                   0x4DB26158u, 0x5005713Cu, 0xEDB88320u, 0xF00F9344u, 0xD6D6A3E8u, 0xCB61B38Cu,
                                   0x9B64C2B0u, 0x86D3D2D4u, 0xA00AE278u, 0xBDBDF21Cu};
    c = ~c;
    while (n--) {
        c ^= *p++;
        c = (c >> 4) ^ T[c & 15u];
        c = (c >> 4) ^ T[c & 15u];
    }
    return ~c;
}

static void kit_name(char *d, const uint8_t *s, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n && s[i]; i++)
        d[i] = s[i] >= 32 && s[i] < 127 ? (char)s[i] : '?';
    d[i] = 0;
}

/* a kit at p (avail bytes readable there): 0 = k is it; < 0 = not a kit, damaged, or one this build can't play */
static int kit_open(kit_t *k, const uint8_t *p, uint32_t avail, int src)
{
    uint32_t total, i;
    if (!p || avail < KIT_HEADER || p[0] != 'S' || p[1] != 'L' || p[2] != 'K' || p[3] != '1')
        return -1;
    total = kit_rd32(p + 8);
    if (kit_rd16(p + 4) != 1u || kit_rd16(p + 6) != KIT_HEADER || total < KIT_HEADER || total > avail)
        return -2;
    if (crc32_more(0, p + 16, total - 16u) != kit_rd32(p + 12))
        return -3;
    if (p[42] < 1u || p[42] > KIT_MAX)
        return -4;
    k->base = p;
    k->size = total;
    k->src = (uint8_t)src;
    k->n = p[42];
    k->bpm = (float)kit_rd16(p + 40) * 0.1f;
    k->hub = p[47] & 1u;
    if (k->hub && kit_rd32(p + 48) >= 2000u && kit_rd32(p + 48) <= 40000u)
        k->bpm = (float)kit_rd32(p + 48) * 0.01f;   /* (the hub's exact tempo: synced at ratio 1, no drift from x10) */
    kit_name(k->name, p + 16, 24);
    for (i = 0; i < k->n; i++) {
        const uint8_t *e = p + 64u + i * KIT_ENTRY;
        kit_sample_t *s = &k->smp[i];
        uint32_t nib = kit_rd32(e), len = kit_rd32(e + 4), rate = kit_rd32(e + 8), ck = kit_rd32(e + 12), ov = kit_rd32(e + 16), j;
        /* every part inside the kit: a damaged entry never sends the engine outside the flash */
        if (len < 2u || rate < 4000u || rate > 96000u || nib < KIT_HEADER || nib + (len + 1u) / 2u > total ||
            ck < KIT_HEADER || ck + 4u * ((len + 127u) / 128u) > total || ov < KIT_HEADER || ov + 2u * KIT_OVERVIEW > total)
            return -5;
        s->s.data = 0;
        s->s.len = len;
        s->s.rate = rate;
        s->s.fmt = SD_FMT_IMA4;
        s->s.ima = p + nib;
        s->s.ckpt = p + ck;
        s->ov = (const int8_t *)(p + ov);
        s->nslices = e[20] >= 2u && e[20] <= SD_MAX_SLICES ? e[20] : 0;
        s->root = e[21] < 128u ? e[21] : 60;
        s->loop = (uint8_t)(e[22] & 1u);
        for (j = 0; j < SD_MAX_SLICES; j++) {
            uint32_t m = kit_rd32(e + 24u + 4u * j);
            s->mark[j] = j == 0 || j >= s->nslices || m >= len ? 0.0f : (float)m / (float)len;
        }
        for (j = 1; j < s->nslices; j++)                   /* rising (sd_sanitize would make them so) */
            if (s->mark[j] < s->mark[j - 1])
                s->mark[j] = s->mark[j - 1];
        kit_name(s->name, e + 88, 16);
    }
    return 0;
}

#include "demo_kit.h"                    /* DEMO_KIT: tools/sdpack.py --demo --c DEMO_KIT */

/* ------------------------------------------------------------- the slots --- */
/* Each part plays one sample of its own, from one of these:
 *   SLOT_DEMO     a sample of the demo kit compiled in
 *   SLOT_POOL     a one-sample kit in the flash's sample pool (POOL_LO .. POOL_HI), where a load put it
 *   (a preview)   a one-sample kit in RAM, fetched to audition while the library is browsed (net.c)
 * The pool is one space for the four: a long break may take most of it, short hits the rest. Where each part's
 * kit lies is the slot table, kept in the store (OBJ_SLOTS) as soon as a load is done. */
#define POOL_LO 0x97000u
#define POOL_HI 0xB9000u                 /* 136 KiB, 34 sectors: below the project (0xB9000), the slots (0xBB000) and the
                                          * store's keep slot [0xBD000, 0xD9000) (app.h; was 0xD6000, 252 KiB) */
_Static_assert(POOL_HI <= SLP_KEEP_LO, "kit.c: the pool must stay below the store's keep slot");
/* a flash region SLOPLER may erase or write: never the keep slot, R or the key sector (every data write checks) */
static int store_safe(uint32_t off, uint32_t n)
{
    return n && off + n > off && !(off < SLP_KEEP_HI && off + n > SLP_KEEP_LO) && !(off < SLP_R_HI && off + n > SLP_R_LO) &&
           off + n <= SLP_KEY_LO;
}
static uint32_t store_refused;           /* writes refused by store_safe (a bug if ever > 0: the host checks say so) */
static int safe_erase_begin(uint32_t off)
{
    if (!store_safe(off, 4096u)) { store_refused++; return -1; }
    return plat_data_erase_begin(off);
}
static int safe_write(uint32_t off, const void *p, uint32_t n)
{
    if (!store_safe(off, n)) { store_refused++; return -1; }
    return plat_data_write(off, p, n);
}
#define POOL_SECTORS ((POOL_HI - POOL_LO) / 4096u)
enum { SLOT_DEMO, SLOT_POOL };

typedef struct {
    kit_sample_t s;                      /* the sample (its first, for a kit of more) */
    float bpm;                           /* its kit's tempo (0: none) */
    char kit[25];                        /* its kit's name */
    uint8_t src, demo;                   /* SLOT_*, the demo's sample */
    uint8_t hub;                         /* a loop from the hub (LOOP SYNCED when kept) */
    uint32_t off, size;                  /* SLOT_POOL: where its kit lies, and how long */
} slot_t;

#define SLOTS_MAGIC 0x534C5431u         /* "SLT1" */
typedef struct {
    uint32_t magic;
    struct { uint8_t src, demo, rsv[2]; uint32_t off, size, crc; } e[4];
} slots_rec_t;

/* a kit image (any of the sources) into a slot: its first sample; 0 = done */
static int slot_from(slot_t *sl, const uint8_t *p, uint32_t avail, int sample)
{
    static kit_t k;                      /* (static: a kit's table is 1 KB) */
    if (kit_open(&k, p, avail, 0) != 0)
        return -1;
    if (sample >= k.n)
        sample = 0;
    sl->s = k.smp[sample];
    sl->bpm = k.bpm;
    sl->hub = k.hub;
    memcpy(sl->kit, k.name, sizeof sl->kit);
    return 0;
}

static void slot_demo(slot_t *sl, int sample)
{
    slot_from(sl, DEMO_KIT, sizeof DEMO_KIT, sample);
    sl->src = SLOT_DEMO;
    sl->demo = (uint8_t)sample;
    sl->off = sl->size = 0;
}

/* a pool region's kit into a slot: 0, or the demo's sample 'fallback' when it is gone or damaged (-1) */
static int slot_pool(slot_t *sl, uint32_t off, uint32_t size, int fallback)
{
    const uint8_t *p = plat_data(off);
    if (off >= POOL_LO && off + size <= POOL_HI && size >= KIT_HEADER && p && slot_from(sl, p, size, 0) == 0) {
        sl->src = SLOT_POOL;
        sl->off = off;
        sl->size = size;
        return 0;
    }
    slot_demo(sl, fallback);
    return -1;
}

/* the pool's sectors in use by the slots (bit k: sector k), the one being replaced left out (skip: -1 none) */
static uint64_t pool_used(const slot_t *sl, int nslots, int skip)
{
    uint64_t m = 0;
    int i;
    for (i = 0; i < nslots; i++) {
        uint32_t a, b;
        if (i == skip || sl[i].src != SLOT_POOL) continue;
        a = (sl[i].off - POOL_LO) / 4096u;
        b = (sl[i].off - POOL_LO + sl[i].size + 4095u) / 4096u;
        for (; a < b && a < POOL_SECTORS; a++) m |= (uint64_t)1 << a;
    }
    return m;
}
/* the longest free run of sectors, in bytes */
static uint32_t pool_room(uint64_t busy)
{
    uint32_t a, run = 0, best = 0;
    for (a = 0; a < POOL_SECTORS; a++) {
        run = (busy >> a & 1u) ? 0 : run + 1u;
        if (run > best) best = run;
    }
    return best * 4096u;
}
/* the first free run of sectors for size bytes (-1: none); 'avoid' too where it can (the part's own, still playing) */
static int32_t pool_find(uint64_t used, uint64_t avoid, uint32_t size)
{
    uint32_t need = (size + 4095u) / 4096u, a, run = 0;
    int pass;
    for (pass = 0; pass < 2; pass++) {
        uint64_t busy = pass == 0 ? used | avoid : used;
        run = 0;
        for (a = 0; a < POOL_SECTORS; a++) {
            run = (busy >> a & 1u) ? 0 : run + 1u;
            if (run == need) return (int32_t)(POOL_LO + (a + 1u - need) * 4096u);
        }
    }
    return -1;
}
