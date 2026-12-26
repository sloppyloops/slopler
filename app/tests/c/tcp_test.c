/* SPDX-License-Identifier: MPL-2.0 */
/* The FM-1's own TCP and DNS (hub.c, the device branch) against a scripted peer, on this machine: DNS (a CNAME, then the
 * A), the handshake (a SYN lost first), the request, the answer in segments the window allows (one dropped, one out of
 * order, one twice), the FIN; and a RST. The body read back byte for byte, every segment's checksum checked both ways.
 *   cc -O2 -o build/tcp_test tests/c/tcp_test.c && build/tcp_test */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define PLAT_POOL
static uint32_t now_ms;
static uint32_t plat_ms(void) { return now_ms; }
static uint32_t plat_wifi_addr(void) { return 0xC0A80142u; }   /* 192.168.1.66 */
static uint32_t plat_net_dns(void) { return 0xC0A80101u; }
static void (*ip_rx)(uint32_t, const uint8_t *, uint32_t);
static void (*udp_rx)(void *, uint32_t, uint16_t, const uint8_t *, uint32_t, int64_t);
static int plat_net_ip_open(uint8_t proto, void (*rx)(uint32_t, const uint8_t *, uint32_t)) { (void)proto; ip_rx = rx; return 0; }
static int plat_net_udp_open(uint16_t port, void (*rx)(void *, uint32_t, uint16_t, const uint8_t *, uint32_t, int64_t), void *c) { (void)port; (void)c; udp_rx = rx; return 0; }
static int plat_net_ip_send(uint8_t proto, uint32_t ip, const void *p, uint32_t n);
static int plat_net_udp_send(uint16_t sp, uint32_t ip, uint16_t port, const void *p, uint32_t n);
#include "../../hub.c"

#define SRV 0x5DB8D822u                  /* the hub's address the DNS gives */
static int fails;
static void check(const char *name, int ok) { printf("%s %s\n", ok ? "  ok  " : "FAIL  ", name); if (!ok) fails++; }

/* ---- the peer ---- */
static uint8_t body[20000];
static uint32_t body_n, srv_isn = 1000000u, srv_nxt, cli_port, cli_nxt, peer_window;
static int syn_seen, drop_first_syn, req_ok, sent_fin, window_broken, rst_mode, csum_bad;
static uint8_t out_q[64][1100];
static uint32_t out_n[64], out_len;
static char req[400];
static void to_client(uint8_t fl, uint32_t seq, const uint8_t *d, uint32_t n)
{
    uint8_t s[1100];
    memset(s, 0, 20);
    be16(s, 80); be16(s + 2, cli_port); be32(s + 4, seq); be32(s + 8, cli_nxt);
    s[12] = 5 << 4; s[13] = fl; be16(s + 14, 65535);
    memcpy(s + 20, d, n);
    be16(s + 16, tcp_csum(SRV, plat_wifi_addr(), s, 20 + n));
    memcpy(out_q[out_len], s, 20 + n); out_n[out_len++] = 20 + n;
}
static int plat_net_ip_send(uint8_t proto, uint32_t ip, const void *pv, uint32_t n)
{
    const uint8_t *p = pv;
    uint32_t h = (uint32_t)(p[12] >> 4) * 4u, len = n - h;
    if (proto != 6 || ip != SRV) return -1;
    if (tcp_csum(plat_wifi_addr(), SRV, p, n) != 0) csum_bad++;
    if (p[13] & 0x02) {                  /* SYN */
        if (drop_first_syn) { drop_first_syn = 0; return 0; }
        syn_seen++;
        cli_port = rd_be16(p); cli_nxt = rd_be32(p + 4) + 1u;
        if (rst_mode) { to_client(0x14, 0, 0, 0); return 0; }
        srv_nxt = srv_isn + 1u;
        to_client(0x12, srv_isn, 0, 0);
        return 0;
    }
    peer_window = rd_be16(p + 14);
    if (len && rd_be32(p + 4) == cli_nxt) {
        memcpy(req, p + h, len < sizeof req - 1 ? len : sizeof req - 1);
        cli_nxt += len;
        req_ok = !strncmp(req, "GET /api/loops/device?x=1 HTTP/1.0\r\nHost: fm1.sloppyloops.io\r\n", 62);
    }
    if (rd_be32(p + 8) - srv_isn - 1u > srv_nxt - srv_isn - 1u + (uint32_t)sent_fin) window_broken++;   /* acked what was never sent (the FIN counts one) */
    return 0;
}
static uint8_t dns_q[64]; static uint32_t dns_n;
static int plat_net_udp_send(uint16_t sp, uint32_t ip, uint16_t port, const void *p, uint32_t n) { (void)sp; if (ip == plat_net_dns() && port == 53) { memcpy(dns_q, p, n); dns_n = n; } return 0; }
static void dns_answer(void)
{
    uint8_t a[200];
    uint32_t o = dns_n;
    memcpy(a, dns_q, dns_n);
    a[2] = 0x81; a[3] = 0x80; a[7] = 2;  /* answers: 2 */
    a[o++] = 0xC0; a[o++] = 12; be16(a + o, 5); be16(a + o + 2, 1); be32(a + o + 4, 60); be16(a + o + 8, 5); o += 10;   /* CNAME -> "edg" */
    a[o++] = 3; memcpy(a + o, "edg", 3); o += 3; a[o++] = 0;
    a[o++] = 0xC0; a[o++] = 12; be16(a + o, 1); be16(a + o + 2, 1); be32(a + o + 4, 60); be16(a + o + 8, 4); o += 10;
    be32(a + o, SRV); o += 4;
    udp_rx(0, plat_net_dns(), 53, a, o, 0);
}
static void deliver(void) { uint32_t i; for (i = 0; i < out_len; i++) ip_rx(SRV, out_q[i], out_n[i]); out_len = 0; }

static int run_get(uint32_t answer_n, int *got_ok)
{
    static uint8_t got[20000];
    uint32_t gn = 0, sent = 0, step, hdr_n;
    char hdr[80];
    int segs = 0;
    for (step = 0; step < 200000 && HG.state != HG_DONE && HG.state != HG_FAIL; step++) {
        now_ms += 1;
        hg_step();
        if (dns_n && !HG.ip && HG.state == HG_DNS && step % 50 == 0) dns_answer();
        deliver();
        if (req_ok && sent < answer_n && step % 3 == 0) {   /* the answer, as the window allows */
            hdr_n = (uint32_t)snprintf(hdr, sizeof hdr, "HTTP/1.0 200 OK\r\nContent-Length: %u\r\n\r\n", (unsigned)body_n);
            {
                static uint8_t all[21000];
                uint32_t k, inflight = srv_nxt - (srv_isn + 1u) - sent;
                (void)inflight;
                memcpy(all, hdr, hdr_n); memcpy(all + hdr_n, body, body_n);
                if (sent == 0) answer_n = hdr_n + body_n;
                k = answer_n - sent;
                if (k > 700u) k = 700u;
                if (k > peer_window) k = peer_window;
                if (k) {
                    segs++;
                    if (segs == 5) { srv_nxt += 0; sent += 0; to_client(0x18, srv_isn + 1u + sent + k, all + sent + k, 100); }   /* out of order: ahead of what is due */
                    if (segs == 7) { sent += 0; }   /* this one lost: */
                    else { to_client(0x18, srv_isn + 1u + sent, all + sent, k); }
                    if (segs == 9) to_client(0x18, srv_isn + 1u + sent, all + sent, k);   /* twice */
                    if (segs != 7) { sent += k; srv_nxt = srv_isn + 1u + sent; }
                }
                if (sent == answer_n && !sent_fin) { to_client(0x19, srv_isn + 1u + sent, 0, 0); sent_fin = 1; }
            }
        }
        if (HG.state == HG_BODY || HG.state == HG_DONE) gn += hg_read(got + gn, sizeof got - gn);
    }
    gn += hg_read(got + gn, sizeof got - gn);
    *got_ok = gn == body_n && !memcmp(got, body, body_n);
    return HG.state;
}

int main(void)
{
    uint32_t i;
    int ok;
    for (i = 0; i < sizeof body; i++) body[i] = (uint8_t)(i * 7u + (i >> 8));
    body_n = 12345;
    drop_first_syn = 1;
    hg_start("/api/loops/device?x=1");
    run_get(1, &ok);
    check("the answer read whole, in order (a SYN lost, segments lost, out of order and twice)", HG.state == HG_DONE && ok);
    check("DNS: the A record after a CNAME", HG.ip == SRV);
    check("the SYN sent again after the loss", syn_seen == 1);
    check("the request as HTTP/1.0 with the Host", req_ok);
    check("every segment's checksum right", csum_bad == 0);
    check("never acknowledged more than was sent", window_broken == 0);
    check("HTTP 200, Content-Length", HG.status == 200 && HG.length == body_n);
    /* a RST to the SYN: the GET fails, says so */
    hg_stop(); TC.st = TS_CLOSED; rst_mode = 1; req_ok = 0; sent_fin = 0;
    hg_start("/api/loops/device?x=1");
    run_get(1, &ok);
    check("a reset: the GET fails (RESET)", HG.state == HG_FAIL && HG.why && !strcmp(HG.why, "RESET"));
    printf(fails ? "tcp: %d FAILED\n" : "tcp: all passed\n", fails);
    return fails != 0;
}
