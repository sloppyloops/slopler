/* SPDX-License-Identifier: MPL-2.0 */
/* The loop hub (docs/LOOPHUB.md): SLOPLER browses the hub's public loops for the song it plays (its tempo, MELODY's
 * key and scale), auditions one (its first bar, into RAM), and keeps it into the part's pool space: the hub sends it
 * already at the song's tempo (whole bars, sample-exact) and in its key, so the part plays it LOOP SYNCED at ratio 1.
 * Every answer is signed (Ed25519 over the request and the body's SHA-256: crypto.c, the key in hubkey.h); the kit's
 * first 16 bytes, its commit, are written only once the signature and the kit's own CRC check, so a cut, changed or
 * replayed answer leaves nothing that plays. HTTP over our own TCP: hub.c. The flash: only the pool (kit.c store_safe).
 * The FM-1 joins the network the SloppyLoops site set it up for (the SLW1 record its onboarding wrote) without a
 * question. LINK (link.c, the Brick over WiFi) shares the UDP port below. Part of app.c (the unity build).
 * (Before 25-12 the samples came from slopler-serve on the local network over UDP: replaced by the hub.) */

#define NET_PORT 47400u                  /* (the Brick's LINK peers on the same port pair) */
#define NET_MY_PORT 47401u
#define NET_KITS 64                      /* the hub's loops held (four index pages) */
#define NET_PAGE 16u
#define NET_SIG 72u                      /* the answer's trailer: "SLS1", u32 body length, the signature */
#define NET_VERIFY_STEPS 12u             /* ladder steps a main-loop pass (~6 ms on the FM-1) */
#define PREVIEW_MAX 16384u

#include "crypto.c"
#include "hubkey.h"                      /* HUB_KEY: the hub's public key (the dev key unless a release build names another) */

typedef struct {
    char id[17];
    uint32_t bpm100;                     /* its own tempo (exact) */
    uint8_t bars, key, scale, roles, nslices;
    uint8_t nsamples;                    /* (always 1: a loop; ui.c tells kits apart by it) */
    uint32_t size, psize;                /* its kit at its own tempo; the preview's room */
    char name[25];
} net_kit_t;

enum { NS_OFF, NS_WAIT_WIFI, NS_LOOKING, NS_READY, NS_ERASE, NS_FETCH, NS_VERIFY, NS_DONE, NS_FAILED, NS_CLIP };
static const char *const NS_NAME[] = {"OFF", "NO WIFI", "LISTING", "READY", "ERASING", "LOADING", "CHECKING", "LOADED", "FAILED",
                                      "SHORTER"};

static struct {
    int state;
    uint32_t server_ip;                  /* nonzero once the hub answered (ui.c: "the server") */
    char server_name[25];
    uint16_t nkits, listed;              /* loops matching (the hub's count), held */
    net_kit_t kit[NET_KITS];
    uint32_t q_bpm100;                   /* the query the list is for: tempo, key, scale */
    uint8_t q_key, q_scale, q_page, q_pages;
    uint32_t list_at, last_heard, hello_at;
    /* a download */
    int dl_kit;                          /* index in kit[] */
    uint32_t dl_base, dl_size, dl_crc;   /* where it goes, the kit's length (the answer's less the trailer) */
    uint32_t erase_at, written;          /* the next sector to erase; the kit's bytes written */
    int dl_part, dl_preview, dl_index;   /* the part it is for; into RAM (preview); an index page (no kit) */
    uint8_t *dl_ram;
    uint32_t dl_cap;                     /* 0, or the bars it was cut to (the hub's whole did not fit) */
    uint32_t dl_max, dl_bars;            /* asked: the room, the bars (0 all) */
    int dl_semis;
    uint8_t dl_atomic;                   /* a keep into free sectors only: the part's own sample untouched until it lands */
    char bind[96];                       /* the request as the signature binds it */
    uint8_t head[16];                    /* the kit's first 16 bytes: written last */
    uint8_t page[256];                   /* bytes on their way to the flash (a page program) */
    uint32_t page_n;
    uint8_t sig[NET_SIG];
    uint32_t sig_n;
    uint32_t bytes_in, started_ms;
    char why[24];
} N;
static sha256_t net_sha;
static ed_verify_t net_ed PLAT_POOL;

static int lkair_wanted(void);             /* link.c: the Brick over the WiFi, on the same port */
static void lkair_rx(uint32_t ip, const uint8_t *p, uint32_t n);
static void lkair_step(void);

/* ------------------------------------------------------------- the link --- */
#ifdef PLAT_HOST
/* the host: the computer's UDP sockets, slopler-serve on this machine (or SLOPLER_SERVER=IP) */
#pragma push_macro("__attribute__")    /* plat_host.c defines __attribute__(x) away: glibc's socket calls need theirs
                                       * (__transparent_union__), or a struct sockaddr * is refused on Linux */
#undef __attribute__
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/select.h>
#include <stdlib.h>
#pragma pop_macro("__attribute__")
static int net_fd = -1;
static void net_rx(void *ctx, uint32_t src_ip, uint16_t src_port, const uint8_t *p, uint32_t n, int64_t at_us);
static int net_up(void)
{
    if (net_fd < 0) {
        struct sockaddr_in a;
        net_fd = socket(AF_INET, SOCK_DGRAM, 0);
        if (net_fd < 0) return 0;
        memset(&a, 0, sizeof a);
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_ANY);
        a.sin_port = 0;
        bind(net_fd, (struct sockaddr *)&a, sizeof a);
        fcntl(net_fd, F_SETFL, O_NONBLOCK);
    }
    return 1;
}
static uint32_t net_broadcast_ip(void)
{
    const char *s = getenv("SLOPLER_SERVER");
    return ntohl(inet_addr(s && *s ? s : "127.0.0.1"));
}
static int net_send(uint32_t ip, const void *p, uint32_t n)
{
    struct sockaddr_in a;
    if (!net_up()) return -1;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(ip);
    a.sin_port = htons(NET_PORT);
    return sendto(net_fd, p, n, 0, (struct sockaddr *)&a, sizeof a) == (ssize_t)n ? 0 : -1;
}
static int net_send_to(uint32_t ip, uint32_t port, const void *p, uint32_t n)   /* another port (the Brick's, link.c); a test may move it */
{
    struct sockaddr_in a;
    const char *s = getenv("SLOPLER_AIR_PORT");
    if (!net_up()) return -1;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(ip);
    a.sin_port = htons((uint16_t)(s && *s ? atoi(s) : (int)port));
    return sendto(net_fd, p, n, 0, (struct sockaddr *)&a, sizeof a) == (ssize_t)n ? 0 : -1;
}
static void net_poll(void)
{
    uint8_t b[1500];
    struct sockaddr_in a;
    socklen_t al = sizeof a;
    ssize_t n;
    if (net_fd < 0) return;
    {                                    /* the simulator outruns the clock: give real answers real time to come */
        fd_set r;
        struct timeval tv = {0, lkair_wanted() ? 1000 : (N.state == NS_FETCH || N.state == NS_LOOKING) ? 3000 : 200};
        FD_ZERO(&r);
        FD_SET(net_fd, &r);
        select(net_fd + 1, &r, 0, 0, &tv);
    }
    while ((n = recvfrom(net_fd, b, sizeof b, 0, (struct sockaddr *)&a, &al)) > 0) {
        net_rx(0, ntohl(a.sin_addr.s_addr), ntohs(a.sin_port), b, (uint32_t)n, 0);
        al = sizeof a;
    }
}
static int net_ready(void) { return net_up(); }
static uint8_t wifi_rec[PLAT_WIFI_STORE_SIZE] __attribute__((aligned(4)));   /* (the simulator's own WiFi keeps its networks here) */
uint8_t *app_wifi_store(void) { return wifi_rec; }
void app_wifi_store_dirty(void) {}
static void wifi_start(void) {}
static const char *wifi_name(void) { return "HOST"; }
#else
/* the FM-1: fm1-base's own WiFi, the network the site set up */
static void net_rx(void *ctx, uint32_t src_ip, uint16_t src_port, const uint8_t *p, uint32_t n, int64_t at_us);
static uint8_t net_opened;
static int net_ready(void)
{
    if (!plat_wifi_addr()) return 0;
    if (!net_opened) net_opened = plat_net_udp_open(NET_MY_PORT, net_rx, 0) == 0;
    return net_opened;
}
static uint32_t net_broadcast_ip(void) { return 0xFFFFFFFFu; }
static int net_send(uint32_t ip, const void *p, uint32_t n) { return plat_net_udp_send(NET_MY_PORT, ip, NET_PORT, p, n); }
static int net_send_to(uint32_t ip, uint32_t port, const void *p, uint32_t n) { return plat_net_udp_send(NET_MY_PORT, ip, (uint16_t)port, p, n); }
static void net_poll(void) {}
static const char *wifi_name(void) { return plat_wifi_ssid(); }

/* The networks the own stack keeps are SLOPLER's (APP_WIFI_STORE): at the first start, the one the SloppyLoops site's
 * onboarding wrote (SLW1, 128-byte records at 0xFF000, the newest seq wins: SSID + the WPA2 key, never the password)
 * becomes the first. Read only: that sector is never written. */
static uint8_t wifi_rec[PLAT_WIFI_STORE_SIZE] __attribute__((aligned(4)));
static uint8_t wifi_rec_dirty;
uint8_t *app_wifi_store(void) { return wifi_rec; }
void app_wifi_store_dirty(void) { wifi_rec_dirty = 1; }

static const uint8_t *slw1_find(void)
{
    const uint8_t *d = plat_data(PLAT_DATA_LO), *sec, *best = 0;
    uint32_t i, best_seq = 0;
    if (!d) return 0;
    sec = d - PLAT_DATA_LO + 0xFF000u;   /* the flash is mapped whole: the key sector read in place */
    for (i = 0; i + 128u <= 0x1000u; i += 128u) {
        const uint8_t *r = sec + i;
        uint32_t seq;
        if (r[0] != 'S' || r[1] != 'L' || r[2] != 'W' || r[3] != '1' || r[4] != 1u || r[5] < 1u || r[5] > 32u ||
            kit_rd16(r + 6) != 128u)
            continue;
        if (crc32_more(0, r, 124u) != kit_rd32(r + 124))
            continue;
        seq = kit_rd32(r + 8);
        if (!best || seq > best_seq) { best = r; best_seq = seq; }
    }
    return best;
}

static void wifi_start(void)
{
    struct wn_store *s = (struct wn_store *)wifi_rec;
    const uint8_t *r;
    if (plat_store_load(OBJ_WIFI, wifi_rec, sizeof wifi_rec) != (int)sizeof wifi_rec || s->mark != WN_MARK)
        memset(wifi_rec, 0, sizeof wifi_rec);
    r = slw1_find();
    if (r) {                             /* the site's network first (once: kept after) */
        uint32_t len = r[5], k;
        int have = 0;
        if (s->mark != WN_MARK) { memset(s, 0, sizeof *s); s->mark = WN_MARK; s->ver = WN_VER; s->mode = WN_MODE_AUTO; }
        for (k = 0; k < WN_SLOTS; k++)
            if (s->n[k].used == 1u && s->n[k].ssid_len == len && !memcmp(s->n[k].ssid, r + 12, len)) have = 1;
        if (!have) {
            for (k = WN_SLOTS - 1u; k > 0u; k--) s->n[k] = s->n[k - 1u];
            memset(&s->n[0], 0, sizeof s->n[0]);
            s->n[0].used = 1;
            s->n[0].ssid_len = (uint8_t)len;
            memcpy(s->n[0].ssid, r + 12, len);
            memcpy(s->n[0].pmk, r + 44, 32);
            s->mode = WN_MODE_AUTO;
            wifi_rec_dirty = 1;
        }
    }
    if (s->mark == WN_MARK)
        plat_wifi_mode(WIFI_MODE_AUTO);
}
static void wifi_save_if_dirty(void)
{
    if (wifi_rec_dirty && !SQ.running) {   /* (a store write stops the sound for a moment: not while playing) */
        wifi_rec_dirty = 0;
        plat_store_save(OBJ_WIFI, wifi_rec, sizeof wifi_rec);
    }
}
#endif

/* ------------------------------------------------------------- LINK's UDP --- */
static void net_rx(void *ctx, uint32_t src_ip, uint16_t src_port, const uint8_t *p, uint32_t n, int64_t at_us)
{
    (void)ctx, (void)src_port, (void)at_us;
    if (n > 8u && p[0] == 'S' && p[1] == 'L' && p[2] == 'K' && p[3] == '1') lkair_rx(src_ip, p, n);
}

#include "hub.c"

/* ------------------------------------------------------------ the query --- */
static char *s_put(char *t, const char *s) { while (*s) *t++ = *s++; *t = 0; return t; }
static char *s_int(char *t, int32_t v)
{
    char b[12];
    int n = 0;
    uint32_t u = v < 0 ? (uint32_t)-v : (uint32_t)v;
    if (v < 0) *t++ = '-';
    do { b[n++] = (char)('0' + u % 10u); u /= 10u; } while (u);
    while (n) *t++ = b[--n];
    *t = 0;
    return t;
}
/* MELODY's scales as the hub names them (hub-api KEY_SCALE_NAMES); RAGA has none there: any */
static const char *const HUB_SCALE[NSCALES] = {"phrygian", "harmonic", "minor", "x"};
static const uint8_t HUB_SCALE_IDX[NSCALES] = {4, 5, 1, 255};
static uint32_t song_bpm100(void) { return (uint32_t)(seq_bpm() * 100.0f + 0.5f); }
/* the semitones that take a loop into the song's key: its root onto the song's (a major-family loop onto the song's
 * relative major: every MELODY scale is a minor one), -6..+5; 0 for an atonal one */
static int song_semis(const net_kit_t *k)
{
    int target, d;
    if (k->key > 11u) return 0;
    target = M.key % 12u;
    if (k->scale == 0u || k->scale == 3u || k->scale == 6u) target = (target + 3) % 12;   /* major, mixolydian, pent-major */
    d = ((target - (int)k->key) % 12 + 12) % 12;
    return d > 5 ? d - 12 : d;
}

static uint8_t net_idx_ram[16u + NET_PAGE * 64u + 16u] __attribute__((aligned(4))) PLAT_POOL;
static uint8_t preview_ram[PREVIEW_MAX] __attribute__((aligned(4))) PLAT_POOL;

static void net_done(int part, int preview, uint32_t off, uint32_t size);   /* ui.c: the part takes it */
static void net_part_quiet(int part);    /* ui.c: the part plays the demo while its own sectors are rewritten */
static void net_keep_failed(int part);   /* ui.c: a keep that did not land: the part back on its own sample */
static int net_fetch_bars(int k, int part, int preview, uint32_t bars);
static void ovc_keep(int k, const uint8_t *kit, uint32_t size);

static void net_fail(const char *why)
{
    uint32_t i;
    for (i = 0; i < 23u && why[i]; i++) N.why[i] = why[i];
    N.why[i] = 0;
    hg_stop();
    N.state = N.dl_index ? (N.listed ? NS_READY : NS_FAILED) : NS_FAILED;
    if (!N.dl_index) app_say("LOAD FAILED", N.why);
    N.list_at = plat_ms();
    if (!N.dl_index && !N.dl_preview && N.dl_part >= 0) net_keep_failed(N.dl_part);
}

static void net_get(const char *path)
{
    hg_start(path);
    sha256_init(&net_sha);
    N.written = N.page_n = N.sig_n = N.bytes_in = 0;
    N.dl_base = N.dl_size = 0;
    N.started_ms = plat_ms();
    N.state = NS_FETCH;
}

/* an index page for the song as it is now */
static void net_list(uint32_t page)
{
    char path[128], *t;
    if (page == 0u) {
        N.q_bpm100 = song_bpm100();
        N.q_key = (uint8_t)(M.key % 12u);
        N.q_scale = (uint8_t)(M.scale % NSCALES);
    }
    N.q_page = (uint8_t)page;
    t = s_put(path, "/api/loops/device?bpm=");
    t = s_int(t, (int32_t)N.q_bpm100);
    t = s_int(s_put(t, "&key="), N.q_key);
    t = s_put(s_put(t, "&scale="), HUB_SCALE[N.q_scale]);
    t = s_int(s_put(t, "&tag=x&page="), (int32_t)page);
    t = s_put(N.bind, "index|");
    t = s_int(t, (int32_t)N.q_bpm100);
    t = s_int(s_put(t, "|"), N.q_key);
    t = s_put(s_put(t, "|"), HUB_SCALE[N.q_scale]);
    t = s_int(s_put(t, "|x|"), (int32_t)page);
    N.dl_index = 1;
    N.dl_preview = 0;
    N.dl_kit = -1;
    N.dl_part = -1;
    N.dl_ram = net_idx_ram;
    N.dl_max = sizeof net_idx_ram;
    N.list_at = plat_ms();
    net_get(path);
}

/* entry k of the list for part: its preview (its first bar) into RAM (preview), or the whole into free sectors of the
 * pool, out of the way of what the part plays now if there is room (else the part goes quiet for its own sectors).
 * Whatever was under way stops: a new turn of the browser is the newest wish */
static int net_fetch(int k, int part, int preview) { return net_fetch_bars(k, part, preview, 0); }
static int net_fetch_bars(int k, int part, int preview, uint32_t bars)
{
    char path[160], *t;
    const net_kit_t *e;
    if (!N.server_ip || k < 0 || k >= N.listed || part < 0) return -1;
    if (N.state == NS_FETCH && N.dl_index) N.q_bpm100 = 0;   /* (a list page cut short by this: listed again soon) */
    e = &N.kit[k];
    if (preview) {
        N.dl_ram = preview_ram;
        N.dl_max = PREVIEW_MAX;
        bars = 1;
    } else {
        /* atomic when it can be: into sectors no part uses (the part's own sample stays whole and playable until the
         * new one has landed and checked out), if they hold the whole loop at least at the hub's lowest rate (about half
         * the index's 22 kHz size, at the song's tempo); else, as before, its own sectors too (the part quiet meanwhile) */
        uint64_t used = pool_used(SL, NPARTS, part), mine = pool_used(SL, NPARTS, -1) & ~used;
        uint32_t free_room = pool_room(used | mine);
        float est = (float)KIT_HEADER + (float)(e->size > KIT_HEADER ? e->size - KIT_HEADER : 0u) *
                    ((float)e->bpm100 / (float)song_bpm100()) * 0.5f;
        N.dl_ram = 0;
        N.dl_atomic = free_room >= KIT_HEADER + 4096u && (float)free_room >= est;
        N.dl_max = N.dl_atomic ? free_room : pool_room(used);
        if (N.dl_max < KIT_HEADER + 4096u) return -3;
    }
    N.dl_index = 0;
    N.dl_kit = k;
    N.dl_part = part;
    N.dl_preview = preview;
    N.dl_bars = bars;
    N.dl_cap = preview ? 0 : bars;
    N.dl_semis = song_semis(e);
    t = s_put(s_put(path, "/api/loops/"), e->id);
    t = s_int(s_put(t, "/slk?bpm="), (int32_t)song_bpm100());
    t = s_int(s_put(t, "&semis="), N.dl_semis);
    t = s_int(s_put(t, "&max="), (int32_t)N.dl_max);
    if (bars) t = s_int(s_put(t, "&bars="), (int32_t)bars);
    t = s_put(s_put(N.bind, "slk|"), e->id);
    t = s_int(s_put(t, "|"), (int32_t)song_bpm100());
    t = s_int(s_put(t, "|"), N.dl_semis);
    t = s_int(s_put(t, "|"), (int32_t)N.dl_max);
    net_get(path);
    return 0;
}

/* the answer's head came: 200 = its length known, the kit placed (and its sectors erased); 413 = the hub's whole does
 * not fit: ask again for the bars it says fit */
static void net_head(void)
{
    uint32_t len = HG.length;
    if (HG.status == 413 && !N.dl_index && !N.dl_preview) {
        N.state = NS_CLIP;               /* (its body, "bars-that-fit=N", read in net_step) */
        return;
    }
    if (HG.status != 200) {
        net_fail(HG.status == 404 ? (N.dl_index ? "NO HUB" : "GONE") : HG.status == 413 ? "NO ROOM" :
                 HG.status == 503 ? "HUB BUSY" : "HUB ERROR");
        return;
    }
    if (len == 0xFFFFFFFFu || len < NET_SIG + 16u || len - NET_SIG > N.dl_max || (!N.dl_index && len - NET_SIG < KIT_HEADER)) {
        net_fail("BAD SIZE");
        return;
    }
    N.dl_size = len - NET_SIG;
    if (!N.dl_ram) {                     /* where it goes: free sectors away from what the part plays, else its own too */
        uint64_t used = pool_used(SL, NPARTS, N.dl_part), own = pool_used(SL, NPARTS, -1) & ~used;
        int32_t at = N.dl_atomic ? pool_find(used | own, 0, N.dl_size) : pool_find(used, own, N.dl_size);
        if (at < 0) { net_fail("NO ROOM"); return; }
        N.dl_base = (uint32_t)at;
        if (own & (((uint64_t)1 << ((N.dl_size + 4095u) / 4096u)) - 1u) << ((uint32_t)at - POOL_LO) / 4096u)
            net_part_quiet(N.dl_part);   /* its own sectors needed: the part plays the demo meanwhile */
        N.erase_at = N.dl_base;
        N.state = NS_ERASE;
    }
}

static void net_flush_page(void)         /* the bytes held, into the flash (the kit's first 16 kept back) */
{
    uint32_t off = N.written - N.page_n, skip = off < 16u ? 16u - off : 0u;
    if (skip > N.page_n) skip = N.page_n;
    if (N.page_n > skip && safe_write(N.dl_base + off + skip, N.page + skip, N.page_n - skip) != 0) { net_fail("WRITE"); return; }
    N.page_n = 0;
}

/* the body: the kit (into RAM or the flash, hashed as it comes), then the trailer */
static void net_body(void)
{
    uint32_t pages = 0, n;
    while (N.state == NS_FETCH && (n = hg_avail()) > 0) {
        if (N.written < N.dl_size) {
            uint8_t *dst;
            uint32_t k = N.dl_size - N.written;
            if (N.dl_ram) { dst = N.dl_ram + N.written; }
            else {
                if (pages >= 4u) break;  /* (four page programs a pass: the sound plays between them) */
                dst = N.page + N.page_n;
                if (k > 256u - N.page_n) k = 256u - N.page_n;
            }
            if (k > n) k = n;
            k = hg_read(dst, k);
            if (!k) break;
            sha256_add(&net_sha, dst, k);
            if (N.written < 16u) memcpy(N.head + N.written, dst, 16u - N.written < k ? 16u - N.written : k);
            N.written += k;
            N.bytes_in += k;
            if (!N.dl_ram) {
                N.page_n += k;
                if (N.page_n == 256u || N.written == N.dl_size) { net_flush_page(); pages++; }
            }
        } else {
            N.sig_n += hg_read(N.sig + N.sig_n, NET_SIG - N.sig_n);
            if (N.sig_n == NET_SIG) break;
        }
    }
    if (N.state != NS_FETCH || N.sig_n < NET_SIG) return;
    {                                    /* the trailer: "SLS1", the body's length, the signature over the request + hash */
        static const char hx[] = "0123456789abcdef";
        uint8_t h[32];
        char msg[8 + sizeof N.bind + 72], *t;
        uint32_t i;
        if (memcmp(N.sig, "SLS1", 4) || kit_rd32(N.sig + 4) != N.dl_size) { net_fail("BAD SIG"); return; }
        sha256_end(&net_sha, h);
        t = s_put(s_put(s_put(msg, "SLS1\n"), N.bind), "\n");
        for (i = 0; i < 32u; i++) { *t++ = hx[h[i] >> 4]; *t++ = hx[h[i] & 15u]; }
        *t = 0;
        if (ed_verify_begin(&net_ed, N.sig + 8, HUB_KEY, (const uint8_t *)msg, (uint32_t)(t - msg)) != 0) { net_fail("BAD SIG"); return; }
        hg_stop();
        N.state = NS_VERIFY;
    }
}

static int net_hub_fields_ok(const uint8_t *p)   /* a kit's hub fields: the loop, the tempo and the bars asked */
{
    uint32_t i;
    const net_kit_t *e = &N.kit[N.dl_kit];
    if (!(p[47] & 1u) || kit_rd32(p + 48) != song_bpm100()) return 0;
    if (N.dl_bars ? p[44] != N.dl_bars : p[44] != e->bars) return 0;
    for (i = 0; i < 12u; i++) if (p[52 + i] != (uint8_t)e->id[i]) return 0;   /* (its first 12: the header ends at 63) */
    return 1;
}

static void net_index_page(void)         /* a checked page: its entries into the list */
{
    const uint8_t *p = net_idx_ram;
    uint32_t n, i, first;
    if (N.dl_size < 16u || memcmp(p, "SLX1", 4) || kit_rd16(p + 4) != 1u || (n = kit_rd16(p + 6)) > NET_PAGE ||
        16u + n * 64u > N.dl_size || kit_rd16(p + 8) != N.q_page) { net_fail("BAD INDEX"); return; }
    if (N.q_page == 0u) N.listed = 0;
    N.q_pages = (uint8_t)(kit_rd16(p + 10) < 4u ? kit_rd16(p + 10) : 4u);
    N.nkits = (uint16_t)(kit_rd32(p + 12) < NET_KITS ? kit_rd32(p + 12) : NET_KITS);
    first = N.listed;
    for (i = 0; i < n && first + i < NET_KITS; i++) {
        const uint8_t *e = p + 16u + 64u * i;
        net_kit_t *k = &N.kit[first + i];
        uint32_t j;
        for (j = 0; j < 16u && e[j]; j++) k->id[j] = e[j] >= 48u && e[j] < 123u ? (char)e[j] : '_';
        k->id[j] = 0;
        k->bpm100 = kit_rd32(e + 16);
        k->bars = e[20];
        k->key = e[21];
        k->scale = e[22];
        k->roles = e[23];
        kit_name(k->name, e + 24, 24);
        k->size = kit_rd32(e + 48);
        k->nslices = e[52];
        k->nsamples = 1;
        k->psize = PREVIEW_MAX;
        N.listed++;
    }
    N.server_ip = 1;
    N.last_heard = plat_ms();
    for (i = 0; i < 24u && "LOOP HUB"[i]; i++) N.server_name[i] = "LOOP HUB"[i];
    N.server_name[i] = 0;
    net_changed = 1;
    if (N.q_page + 1u < N.q_pages && N.listed < NET_KITS) net_list(N.q_page + 1u);
    else { N.state = NS_READY; N.dl_index = 0; }
}

static void net_verified(void)           /* the signature holds: the kit's own checks, then its commit */
{
    const uint8_t *p = N.dl_ram ? N.dl_ram : plat_data(N.dl_base);
    if (N.dl_index) { net_index_page(); return; }
    if (!p) { net_fail("POOL"); return; }
    if (crc32_more(0, p + 16, N.dl_size - 16u) != kit_rd32(N.head + 12)) { net_fail("CRC"); return; }
    if (!net_hub_fields_ok(p)) { net_fail("NOT ASKED"); return; }
    if (N.dl_ram) memcpy(N.dl_ram, N.head, 16);
    else if (safe_write(N.dl_base, N.head, 16) != 0) { net_fail("WRITE"); return; }
    N.state = NS_DONE;
    if (N.dl_preview) ovc_keep(N.dl_kit, N.dl_ram, N.dl_size);
    net_done(N.dl_part, N.dl_preview, N.dl_base, N.dl_size);
}

/* ------------------------------------------------------------- pictures --- */
/* an entry's picture: its preview's overview (its first bar), kept for the last few entries heard */
#define OVC 3
static struct { int16_t entry; int8_t ov[2 * 240]; } OVCACHE[OVC];
static uint32_t ovc_next;
static void ovc_keep(int k, const uint8_t *kit, uint32_t size)
{
    static kit_t kk;
    uint32_t i;
    if (kit_open(&kk, kit, size, 0) != 0) return;
    for (i = 0; i < OVC; i++) if (OVCACHE[i].entry == k + 1) break;
    if (i == OVC) i = ovc_next++ % OVC;
    OVCACHE[i].entry = (int16_t)(k + 1);
    memcpy(OVCACHE[i].ov, kk.smp[0].ov, sizeof OVCACHE[i].ov);
    net_changed = 1;
}
static void net_ask_overview(int k) { (void)k; }   /* (it comes with the preview) */
static const int8_t *overview_of(int k)
{
    uint32_t i;
    for (i = 0; i < OVC; i++) if (OVCACHE[i].entry == k + 1) return OVCACHE[i].ov;
    return 0;
}

/* ------------------------------------------------------------------ step --- */

static void net_step(void)
{
    uint32_t now = plat_ms(), i;
    static uint8_t erasing;
    net_poll();
    hg_step();
    switch (N.state) {
    case NS_OFF:
        N.state = NS_WAIT_WIFI;
        break;
    case NS_WAIT_WIFI:
        if (net_ready() && now - N.list_at > 3000u) net_list(0);
        break;
    case NS_READY: case NS_DONE: case NS_FAILED:
        /* the list follows the song: a new tempo or key (settled for 2 s), else fresh every 5 minutes */
        if (!net_ready()) { N.state = NS_WAIT_WIFI; break; }
        if ((N.q_bpm100 != song_bpm100() || N.q_key != M.key % 12u || N.q_scale != M.scale % NSCALES)) {
            if (!N.hello_at) N.hello_at = now;
            else if (now - N.hello_at > 2000u) { N.hello_at = 0; net_list(0); }
        } else N.hello_at = 0;
        if (N.state != NS_FETCH && now - N.list_at > (N.server_ip ? 300000u : 15000u)) net_list(0);
        break;
    case NS_CLIP:                        /* 413: "bars-that-fit=N": the first N bars asked for */
        if (HG.state == HG_FAIL) { net_fail(HG.why ? HG.why : "CUT"); break; }
        if (HG.state == HG_BODY || HG.state == HG_DONE) {
            char b[40];
            uint32_t n = 0, bars = 0;
            if (HG.length == 0xFFFFFFFFu || HG.length >= sizeof b) { net_fail("NO ROOM"); break; }
            if (hg_avail() < HG.length) {    /* (all of it in hand first) */
                if (now - N.started_ms > 8000u) net_fail("SLOW");
                break;
            }
            n = hg_read((uint8_t *)b, sizeof b - 1u);
            b[n] = 0;
            for (i = 0; i + 14u <= n; i++)
                if (!memcmp(b + i, "bars-that-fit=", 14)) { const char *q = b + i + 14; while (*q >= '0' && *q <= '9') bars = bars * 10u + (uint32_t)(*q++ - '0'); }
            hg_stop();
            if (bars < 1u || bars >= N.kit[N.dl_kit].bars || N.dl_bars) { net_fail("NO ROOM"); break; }
            if (net_fetch_bars(N.dl_kit, N.dl_part, 0, bars) != 0) net_fail("NO ROOM");
        }
        break;
    case NS_ERASE: {
        uint32_t end = N.dl_base + ((N.dl_size + 4095u) & ~4095u);   /* (the network waits meanwhile: its window shut) */
        if (erasing) {
            int r = plat_data_erase_more();
            if (r < 0) { erasing = 0; net_fail("ERASE"); break; }
            if (r == 0) { erasing = 0; N.erase_at += 4096u; }
            break;
        }
        if (N.erase_at >= end) { N.state = NS_FETCH; break; }
        {
            int r = safe_erase_begin(N.erase_at);
            if (r < 0) { net_fail("ERASE"); break; }
            if (r == 0) N.erase_at += 4096u; else erasing = 1;
        }
        break;
    }
    case NS_FETCH:
        if (HG.state == HG_FAIL) { net_fail(HG.why ? HG.why : "CUT"); break; }
        if (HG.state == HG_BODY || HG.state == HG_DONE) {
            if (!N.dl_size) { net_head(); if (N.state != NS_FETCH) break; }
            net_body();
            if (N.state == NS_FETCH && HG.state == HG_DONE && hg_avail() == 0 && N.sig_n < NET_SIG) net_fail("CUT");
        }
        break;
    case NS_VERIFY:
        for (i = 0; i < NET_VERIFY_STEPS; i++) {
            int r = ed_verify_step(&net_ed);
            if (r > 0) { net_verified(); break; }
            if (r < 0) { net_fail("BAD SIG"); break; }
        }
        break;
    }
#ifndef PLAT_HOST
    wifi_save_if_dirty();
#endif
}

void app_loop(void) { net_step(); lkair_step(); }

static void net_init(void)
{
    memset(&N, 0, sizeof N);
    N.dl_kit = -1;
    N.dl_part = -1;
    wifi_start();
}
