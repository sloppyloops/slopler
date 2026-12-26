/* SPDX-License-Identifier: MPL-2.0 */
/* One plain HTTP/1.0 GET at a time to the loop hub's device mirror (docs/LOOPHUB.md): http://fm1.sloppyloops.io.
 * The FM-1: fm1-base's own WiFi speaks UDP only, so this is the client's own TCP (one connection, the server's bytes
 * taken in order, the window what the ring has room for: the hub is paced by how fast the flash takes them) and DNS
 * over UDP, on the base's plat_net_ip_open / plat_net_udp_*. The host simulator: the computer's TCP sockets, to
 * SLOPLER_HUB=IP:PORT (tools/hubsim.py), else nothing (no hub). Integrity is not this file's: net.c checks the
 * signature over what it read. Part of app.c (the unity build); tests/c/tcp_test.c drives the FM-1's side alone. */

#define HUB_HOST "fm1.sloppyloops.io"
#define HUB_RING 2048u                   /* the bytes held between the network and the reader (the TCP window) */
#define HUB_HEAD_MAX 384u                /* the answer's status line and headers */

enum { HG_IDLE, HG_DNS, HG_CONNECT, HG_HEAD, HG_BODY, HG_DONE, HG_FAIL };
static struct {
    int state;
    char path[160];
    uint32_t ip;                         /* the hub's address (host order), once known */
    int status;                          /* HTTP status */
    uint32_t length, got;                /* Content-Length (0xFFFFFFFF: not given), the body's bytes read so far */
    char head[HUB_HEAD_MAX];
    uint32_t head_n, started_ms, heard_ms;
    const char *why;
} HG;

static uint8_t hub_ring[HUB_RING] __attribute__((aligned(4))) PLAT_POOL;
static uint32_t hub_r, hub_w;            /* ring read / write counts (free-running) */
static uint32_t hub_have(void) { return hub_w - hub_r; }
static uint32_t hub_room(void) { return HUB_RING - hub_have(); }
static void hub_put(const uint8_t *p, uint32_t n)
{
    while (n--) hub_ring[hub_w++ % HUB_RING] = *p++;
}
static uint32_t hub_take(uint8_t *p, uint32_t max)
{
    uint32_t n = 0;
    while (n < max && hub_r != hub_w) p[n++] = hub_ring[hub_r++ % HUB_RING];
    return n;
}
static int hub_closed;                   /* the server closed its side (FIN / EOF) */

/* ------------------------------------------------------------- transport --- */
#ifdef PLAT_HOST
#pragma push_macro("__attribute__")
#undef __attribute__
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>
#pragma pop_macro("__attribute__")
static int hub_fd = -1, hub_up;
static uint16_t hub_port = 80;
static char hub_req[300];
static uint32_t hub_req_n;
static int tp_resolve(void)              /* SLOPLER_HUB=IP[:PORT]: the test hub; unset: no hub (as an FM-1 without WiFi) */
{
    const char *s = getenv("SLOPLER_HUB");
    char ip[64];
    const char *c;
    size_t n;
    if (!s || !*s) return -1;
    c = strchr(s, ':');
    n = c ? (size_t)(c - s) : strlen(s);
    if (n >= sizeof ip) return -1;
    memcpy(ip, s, n);
    ip[n] = 0;
    hub_port = (uint16_t)(c ? atoi(c + 1) : 80);
    HG.ip = ntohl(inet_addr(ip));
    return 1;
}
static void tp_close(void)
{
    if (hub_fd >= 0) close(hub_fd);
    hub_fd = -1;
    hub_up = 0;
}
static int tp_connect_(void);
static int tp_connect(void)              /* 1 connected (the request sent), 0 not yet, -1 refused */
{
    int r;
    if (hub_up) return 1;
    r = tp_connect_();
    if (r > 0) hub_up = 1;
    return r;
}
static int tp_connect_(void)
{
    if (hub_fd < 0) {
        struct sockaddr_in a;
        hub_fd = socket(AF_INET, SOCK_STREAM, 0);
        if (hub_fd < 0) return -1;
        fcntl(hub_fd, F_SETFL, O_NONBLOCK);
        memset(&a, 0, sizeof a);
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(HG.ip);
        a.sin_port = htons(hub_port);
        if (connect(hub_fd, (struct sockaddr *)&a, sizeof a) == 0)
            return send(hub_fd, hub_req, hub_req_n, 0) == (ssize_t)hub_req_n ? 1 : -1;
        return errno == EINPROGRESS ? 0 : -1;
    } else {
        fd_set w;
        struct timeval tv = {0, 2000};
        int err = 0;
        socklen_t l = sizeof err;
        FD_ZERO(&w);
        FD_SET(hub_fd, &w);
        if (select(hub_fd + 1, 0, &w, 0, &tv) <= 0) return 0;
        getsockopt(hub_fd, SOL_SOCKET, SO_ERROR, &err, &l);
        if (err) return -1;
        return send(hub_fd, hub_req, hub_req_n, 0) == (ssize_t)hub_req_n ? 1 : -1;
    }
}
static int tp_send(const void *p, uint32_t n)   /* the request: queued, sent once connected (tp_connect) */
{
    if (n > sizeof hub_req) return -1;
    memcpy(hub_req, p, n);
    hub_req_n = n;
    return 0;
}
static void tp_poll(void)                /* what came, into the ring (as much as it has room for: the window) */
{
    uint8_t b[1024];
    ssize_t n;
    uint32_t room;
    if (hub_fd < 0 || hub_closed) return;
    {                                    /* (the simulator outruns the clock: give the answer real time to come) */
        fd_set r;
        struct timeval tv = {0, 1500};
        FD_ZERO(&r);
        FD_SET(hub_fd, &r);
        select(hub_fd + 1, &r, 0, 0, &tv);
    }
    while ((room = hub_room()) > 0 && (n = recv(hub_fd, b, room < sizeof b ? room : sizeof b, 0)) != 0) {
        if (n < 0) { if (errno != EAGAIN && errno != EWOULDBLOCK) hub_closed = 1; return; }
        hub_put(b, (uint32_t)n);
        HG.heard_ms = plat_ms();
    }
    if (room && n == 0) hub_closed = 1;
}
static int tp_failed(void) { return 0; }
static const char *tp_why(void) { return "NO HUB"; }
#else
/* the FM-1: TCP and DNS of our own over fm1-base's own WiFi (no lwIP) */
#define TCP_MSS 880u                     /* what a segment may carry to us: the own stack takes frames of 1 KB with every header */
#define TCP_MY_PORT_LO 49200u
#define DNS_PORT_MINE 47402u
enum { TS_CLOSED, TS_SYN, TS_OPEN, TS_FAILED };
static struct {
    int st;
    uint16_t lport;
    uint32_t snd_una, snd_nxt, rcv_nxt, isn;
    uint8_t req[300];                    /* what we send: the request (sent once, again until it is acknowledged) */
    uint32_t req_n, sent_ms, tries, adv;  /* adv: the window last advertised */
    uint8_t dns_tries, dns_open;
    uint32_t dns_ms;
    uint16_t dns_id;
} TC;
static uint16_t tcp_csum(uint32_t src, uint32_t dst, const uint8_t *seg, uint32_t n)
{
    uint32_t s = (src >> 16) + (src & 0xFFFFu) + (dst >> 16) + (dst & 0xFFFFu) + 6u + n, i;
    for (i = 0; i + 1u < n; i += 2u) s += (uint32_t)seg[i] << 8 | seg[i + 1u];
    if (n & 1u) s += (uint32_t)seg[n - 1u] << 8;
    while (s >> 16) s = (s & 0xFFFFu) + (s >> 16);
    return (uint16_t)~s;
}
static void be16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void be32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static uint32_t rd_be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint32_t rd_be16(const uint8_t *p) { return (uint32_t)p[0] << 8 | p[1]; }
static uint32_t tcp_window(void) { uint32_t r = hub_room(); return r < TCP_MSS ? 0 : r; }   /* (no silly windows) */
static int tcp_seg(uint8_t flags, uint32_t seq, const uint8_t *data, uint32_t n)
{
    uint8_t s[20 + 4 + 300];
    uint32_t h = flags & 0x02u ? 24u : 20u;
    if (n > sizeof s - h) return -1;
    memset(s, 0, h);
    be16(s, TC.lport);
    be16(s + 2, 80);
    be32(s + 4, seq);
    be32(s + 8, flags & 0x10u ? TC.rcv_nxt : 0);
    s[12] = (uint8_t)((h / 4u) << 4);
    s[13] = flags;
    TC.adv = tcp_window();
    be16(s + 14, TC.adv);
    if (h == 24u) { s[20] = 2; s[21] = 4; be16(s + 22, TCP_MSS); }   /* MSS */
    if (n) memcpy(s + h, data, n);
    be16(s + 16, tcp_csum(plat_wifi_addr(), HG.ip, s, h + n));
    return plat_net_ip_send(6, HG.ip, s, h + n);
}
static void tcp_rx(uint32_t src, const uint8_t *p, uint32_t n)
{
    uint32_t h, seq, ack, len;
    uint8_t fl;
    if (src != HG.ip || n < 20u || rd_be16(p) != 80u || rd_be16(p + 2) != TC.lport || TC.st == TS_CLOSED || TC.st == TS_FAILED)
        return;
    if (tcp_csum(src, plat_wifi_addr(), p, n) != 0) return;   /* (a sum over the whole with its own field gives 0) */
    h = (uint32_t)(p[12] >> 4) * 4u;
    if (h < 20u || h > n) return;
    seq = rd_be32(p + 4);
    ack = rd_be32(p + 8);
    fl = p[13];
    len = n - h;
    if (fl & 0x04u) { TC.st = TS_FAILED; HG.why = "RESET"; return; }   /* RST */
    if (TC.st == TS_SYN) {
        if ((fl & 0x12u) != 0x12u || ack != TC.isn + 1u) return;   /* SYN+ACK of ours */
        TC.rcv_nxt = seq + 1u;
        TC.snd_una = ack;
        TC.st = TS_OPEN;
        HG.heard_ms = plat_ms();
        tcp_seg(0x18u, TC.snd_nxt, TC.req, TC.req_n);             /* the request, with the handshake's ACK */
        TC.snd_nxt += TC.req_n;
        TC.sent_ms = plat_ms();
        TC.tries = 1;
        return;
    }
    if ((fl & 0x10u) && (int32_t)(ack - TC.snd_una) > 0 && (int32_t)(ack - TC.snd_nxt) <= 0) TC.snd_una = ack;
    if (seq == TC.rcv_nxt && len) {                           /* in order: as much as the ring takes */
        uint32_t k = len < hub_room() ? len : hub_room();
        hub_put(p + h, k);
        TC.rcv_nxt += k;
        HG.heard_ms = plat_ms();
        if (k == len && (fl & 0x01u)) { TC.rcv_nxt++; hub_closed = 1; }
    } else if (seq == TC.rcv_nxt && (fl & 0x01u)) {
        TC.rcv_nxt++;
        hub_closed = 1;
        HG.heard_ms = plat_ms();
    }
    tcp_seg(0x10u, TC.snd_nxt, 0, 0);                         /* ACK all we hold (again, for one out of order) */
}
static void dns_rx(void *ctx, uint32_t src_ip, uint16_t src_port, const uint8_t *p, uint32_t n, int64_t at_us)
{
    uint32_t o = 12, q, an, i;
    (void)ctx, (void)src_ip, (void)at_us;
    if (src_port != 53u || n < 12u || rd_be16(p) != TC.dns_id || !(p[2] & 0x80u) || (p[3] & 0x0Fu)) return;
    q = rd_be16(p + 4);
    an = rd_be16(p + 6);
    for (i = 0; i < q; i++) {                                /* the question(s), skipped */
        while (o < n && p[o] && !(p[o] & 0xC0u)) o += 1u + p[o];
        o += o < n && (p[o] & 0xC0u) ? 2u : 1u;
        o += 4u;
    }
    for (i = 0; i < an && o + 12u <= n; i++) {               /* the first A record (CNAMEs before it skipped) */
        uint32_t type, rdlen;
        while (o < n && p[o] && !(p[o] & 0xC0u)) o += 1u + p[o];
        o += o < n && (p[o] & 0xC0u) ? 2u : 1u;
        if (o + 10u > n) return;
        type = rd_be16(p + o);
        rdlen = rd_be16(p + o + 8u);
        o += 10u;
        if (o + rdlen > n) return;
        if (type == 1u && rdlen == 4u) { HG.ip = rd_be32(p + o); return; }
        o += rdlen;
    }
}
static void dns_ask(void)
{
    uint8_t b[64];
    uint32_t o = 12;
    const char *s = HUB_HOST;
    memset(b, 0, 12);
    TC.dns_id = (uint16_t)(plat_ms() * 2654435761u >> 16);
    be16(b, TC.dns_id);
    b[2] = 0x01;                         /* recursion desired */
    b[5] = 1;                            /* one question */
    while (*s) {
        const char *d = s;
        uint32_t k = 0;
        while (d[k] && d[k] != '.') k++;
        b[o++] = (uint8_t)k;
        memcpy(b + o, d, k);
        o += k;
        s = d + k + (d[k] == '.');
    }
    b[o++] = 0;
    be16(b + o, 1);                      /* A */
    be16(b + o + 2, 1);                  /* IN */
    o += 4u;
    if (!TC.dns_open) TC.dns_open = plat_net_udp_open(DNS_PORT_MINE, dns_rx, 0) == 0;
    plat_net_udp_send(DNS_PORT_MINE, plat_net_dns(), 53, b, o);
    TC.dns_ms = plat_ms();
    TC.dns_tries++;
}
static int tp_resolve(void)              /* 1 known, 0 asking, -1 none */
{
    static uint8_t opened;
    if (!plat_wifi_addr() || !plat_net_dns()) return -1;
    if (!opened) opened = plat_net_ip_open(6, tcp_rx) == 0;
    if (HG.ip) return 1;
    if (!TC.dns_tries || plat_ms() - TC.dns_ms > 1000u) {
        if (TC.dns_tries >= 4u) return -1;
        dns_ask();
    }
    return 0;
}
static void tp_close(void)
{
    if (TC.st == TS_OPEN || TC.st == TS_SYN) tcp_seg(0x14u, TC.snd_nxt, 0, 0);   /* RST+ACK: we are done with it */
    TC.st = TS_CLOSED;
}
static int tp_connect(void)
{
    uint32_t now = plat_ms();
    if (TC.st == TS_CLOSED) {
        TC.lport = (uint16_t)(TCP_MY_PORT_LO + (now * 7u + TC.lport) % 1000u);
        TC.isn = now * 2654435761u ^ 0x5A5A1234u;
        TC.snd_una = TC.isn;
        TC.snd_nxt = TC.isn + 1u;
        TC.st = TS_SYN;
        TC.tries = 1;
        TC.sent_ms = now;
        tcp_seg(0x02u, TC.isn, 0, 0);
        return 0;
    }
    if (TC.st == TS_FAILED) return -1;
    if (TC.st == TS_SYN) {
        if (now - TC.sent_ms > 1000u) {
            if (++TC.tries > 5u) { HG.why = "NO ANSWER"; return -1; }
            TC.sent_ms = now;
            tcp_seg(0x02u, TC.isn, 0, 0);
        }
        return 0;
    }
    return 1;
}
static int tp_send(const void *p, uint32_t n)   /* the request: sent with the handshake's end (tcp_rx) */
{
    if (n > sizeof TC.req) return -1;
    memcpy(TC.req, p, n);
    TC.req_n = n;
    return 0;
}
static void tp_poll(void)
{
    uint32_t now = plat_ms();
    if (TC.st != TS_OPEN) return;
    if (TC.snd_una != TC.snd_nxt && now - TC.sent_ms > 1000u) {   /* the request not acknowledged: again */
        if (++TC.tries > 5u) { TC.st = TS_FAILED; HG.why = "NO ANSWER"; return; }
        TC.sent_ms = now;
        tcp_seg(0x18u, TC.snd_una, TC.req, TC.req_n);
    }
    if (TC.adv < TCP_MSS && tcp_window() >= TCP_MSS) tcp_seg(0x10u, TC.snd_nxt, 0, 0);   /* the window open again */
}
static int tp_failed(void) { return TC.st == TS_FAILED; }
static const char *tp_why(void) { return !plat_wifi_addr() ? "NO WIFI" : "NO DNS"; }
#endif

/* ------------------------------------------------------------------ HTTP --- */
static void hub_reset(void)
{
    tp_close();
    hub_r = hub_w = 0;
    hub_closed = 0;
    HG.head_n = 0;
    HG.status = 0;
    HG.length = 0xFFFFFFFFu;
    HG.got = 0;
}
/* GET path (with its query) from the hub: 0 started */
static int hg_start(const char *path)
{
    uint32_t n = 0;
    hub_reset();
    while (path[n] && n < sizeof HG.path - 1u) { HG.path[n] = path[n]; n++; }
    HG.path[n] = 0;
    HG.why = 0;
    HG.started_ms = HG.heard_ms = plat_ms();
    HG.state = HG_DNS;
    return 0;
}
static void hg_fail(const char *why)
{
    if (!HG.why) HG.why = why;
    tp_close();
    HG.state = HG_FAIL;
}
static void hg_stop(void) { hub_reset(); HG.state = HG_IDLE; }
static int hg_head_parse(void)           /* the status line and Content-Length; 0 = done */
{
    const char *h = HG.head;
    uint32_t i;
    if (HG.head_n < 12u || memcmp(h, "HTTP/1.", 7) || h[8] != ' ') return -1;
    HG.status = (h[9] - '0') * 100 + (h[10] - '0') * 10 + (h[11] - '0');
    for (i = 0; i + 16u < HG.head_n; i++) {
        if ((h[i] == '\n') && (h[i + 1] == 'C' || h[i + 1] == 'c') && !memcmp(h + i + 2, "ontent-", 7) &&
            (h[i + 9] == 'L' || h[i + 9] == 'l') && !memcmp(h + i + 10, "ength:", 6)) {
            uint32_t j = i + 16u, v = 0;
            while (h[j] == ' ') j++;
            while (h[j] >= '0' && h[j] <= '9' && v < 100000000u) v = v * 10u + (uint32_t)(h[j++] - '0');
            HG.length = v;
        }
    }
    return 0;
}
/* the body's bytes in hand now (a reader takes them in its own time: the window waits for it) */
static uint32_t hg_read(uint8_t *p, uint32_t max)
{
    uint32_t n;
    if (HG.state != HG_BODY && HG.state != HG_DONE) return 0;
    if (HG.length != 0xFFFFFFFFu && max > HG.length - HG.got) max = HG.length - HG.got;
    n = hub_take(p, max);
    HG.got += n;
    return n;
}
static uint32_t hg_avail(void)
{
    uint32_t n = hub_have();
    if (HG.length != 0xFFFFFFFFu && n > HG.length - HG.got) n = HG.length - HG.got;
    return n;
}
static int hg_body_done(void) { return HG.length != 0xFFFFFFFFu ? HG.got >= HG.length : hub_closed && !hub_have(); }

static void hg_step(void)
{
    uint32_t now = plat_ms();
    switch (HG.state) {
    case HG_DNS: {
        int r = tp_resolve();
        if (r < 0) { hg_fail(tp_why()); break; }
        if (r > 0) {                     /* the request, queued: it goes out as the connection opens */
            static const char *const part[3] = {"GET ", 0, " HTTP/1.0\r\nHost: " HUB_HOST "\r\nUser-Agent: SLOPLER\r\n\r\n"};
            char req[sizeof HG.path + 96];
            uint32_t n = 0, k;
            for (k = 0; k < 3u; k++) {
                const char *q = part[k] ? part[k] : HG.path;
                while (*q && n < sizeof req) req[n++] = *q++;
            }
            if (n >= sizeof req || tp_send(req, n) != 0) { hg_fail("SEND"); break; }
            HG.state = HG_CONNECT;
        } else if (now - HG.started_ms > 6000u) hg_fail("NO DNS");
        break;
    }
    case HG_CONNECT: {
        int r = tp_connect();
        if (r < 0) { hg_fail("NO HUB"); break; }
        if (r == 0) { if (now - HG.started_ms > 8000u) hg_fail("NO HUB"); break; }
        HG.heard_ms = now;
        HG.state = HG_HEAD;
        break;
    }
    case HG_HEAD:
        tp_poll();
        while (hub_have() && HG.head_n < HUB_HEAD_MAX - 1u) {
            HG.head[HG.head_n++] = (char)hub_ring[hub_r++ % HUB_RING];
            HG.head[HG.head_n] = 0;
            if (HG.head_n >= 4u && !memcmp(HG.head + HG.head_n - 4u, "\r\n\r\n", 4)) {
                if (hg_head_parse() != 0) { hg_fail("BAD ANSWER"); return; }
                HG.state = HG_BODY;
                return;
            }
        }
        if (HG.head_n >= HUB_HEAD_MAX - 1u) { hg_fail("BAD ANSWER"); break; }
        if (tp_failed() || (hub_closed && !hub_have())) hg_fail("CUT");
        else if (now - HG.heard_ms > 5000u) hg_fail("SLOW");
        break;
    case HG_BODY:
        tp_poll();
        if (hg_body_done()) { HG.state = HG_DONE; tp_close(); break; }
        if (tp_failed() || (hub_closed && !hub_have() && HG.length != 0xFFFFFFFFu)) hg_fail("CUT");
        else if (now - HG.heard_ms > 5000u && hub_room()) hg_fail("SLOW");   /* (a full ring is the reader's wait) */
        break;
    default:
        break;
    }
}
