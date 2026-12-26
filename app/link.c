/* SPDX-License-Identifier: MPL-2.0 */
/* LINK: the FM-1 as a hand on SLOPLER on the TrimUI Brick, over the USB cable (the Brick is the host). The Brick makes
 * the sound and keeps the song; here are the keys, and four roles for them on the first four black keys, where the four
 * parts are when it plays alone: TUNE, 808, SAMPLE, DRUMS. What goes out is SLOPLER LINK's (the Brick's DEVICES.md): a
 * MIDI channel a kind of action. What comes back: the same notes as lights (velocity: how bright, 127 red: sounding,
 * held, on), the clock, and on channel 16 the song: root, scale, tempo, bar.
 * No button starts it. The channel-16 state arriving is the link; the cable out, or the Brick's app closed (its
 * heartbeat gone), ends it: the FM-1 lets everything go and plays alone, in the song's tempo and key.
 * Without a cable, over the WiFi, it is asked for (GLOBAL, then SEL), as both may well be in one house and not together:
 * AIR below, the same messages in packets (the Brick's src/air.c). The cable wins. Part of ui.c. */
enum { LR_TUNE, LR_BASS, LR_SAMPLE, LR_DRUMS, NLR };
static const char *const LR_NAME[NLR] = {"TUNE", "808", "SAMPLE", "DRUMS"};
static const uint8_t LR_CH[NLR] = {3, 2, 1, 4}, LR_KEYS[NLR] = {15, 8, 16, 16}, LR_LOUD[NLR] = {5, 2, 3, 1}, LR_PART[NLR] = {12, 9, 10, 8};
static const uint16_t LR_COL[NLR] = {C_SAW, C_808, GREY(200), GREY(232)};
enum { LC_ROLL = 5, LC_FX = 6, LC_DO = 8 };
enum { LD_PLAY, LD_UNDO, LD_REDO, LD_REC, LD_START, LD_STOP, LD_VIBE = 18, LD_IDEA = 20, LD_PAT = 24, LD_SONG = 26, LD_SIZE = 28, LD_BARS = 30 };
/* black 5..11 as on the keys' own labels: three rolls of what is in hand, then the link's effects 0 reverse, 1 half, 5 tape, 6 echo */
static const uint8_t LFX[7] = {1, 2, 4, 0, 1, 5, 6};             /* (the first three: channel 5's rates, 1/8 1/16 1/32) */
static const char *const LFX_NAME[7] = {"ROLL 1/8", "ROLL 1/16", "ROLL 1/32", "REVERSE", "HALF SPEED", "TAPE STOP", "ECHO"};
/* the rows: where their steps are (channel, first note) and their rolls (channel 5) */
#define NLROW 8
static const uint8_t LROW_CH[NLROW] = {7, 7, 7, 7, 7, 8, 6, 8}, LROW_AT[NLROW] = {0, 16, 32, 48, 64, 64, 48, 48}, LROW_ROLL[NLROW] = {40, 0, 8, 16, 32, 24, 48, 32};
static const char *const LROW_NAME[NLROW] = {"808", "KICK", "SNARE", "HAT", "SAMPLE", "EXTRA", "PERC", "TUNE"};
static const uint8_t LDRUM[5] = {1, 2, 3, 5, 6};                 /* ALGO goes round these */
/* a step held: the knobs are about it, as on the Fire. K1-K4, then SELECT, ALGO, PRESET: the Brick's knobs 81-88 */
static const char *const LK_HIT[7] = {"LOUD", "ROLL", "CHANCE", "SOUND", "SLICE", "PITCH", "BACKWARDS"};
static const uint8_t LK_HITCC[7] = {81, 82, 83, 84, 87, 88, 86};

static volatile struct {                 /* the render writes it (midi_in), the main loop reads */
    uint8_t cc[19], got, on, known;      /* controllers 1..11, 12..18 what a knob made of it, in letters, 19 when that is new; got: bit i once i+1 came; known: the state is this cable's */
    uint8_t lamp[8][40];                 /* the lights: channel - 1, two notes a byte, each 0 off .. 15 red (LAMP_V) */
    uint32_t at, first, pulse, changed;
} LS;
static struct { uint8_t on, role, all, seq, row, was_all, held[NKEYS], hch[NKEYS]; uint32_t was_change; int turn; uint32_t turn_at; int dir; uint32_t steps; uint8_t told, say; } LU;      /* steps: the keys that hold one */

/* the WiFi: every message goes along until the Brick has said it heard it, so a lost packet costs a moment, never a key that hangs */
#define AIR_PORT 47402u
#define AIR_EV 16u
static struct { uint8_t want, on, unsent, ev[AIR_EV][3]; uint16_t ses, seq, ack; uint32_t ip, sent, heard, since, hello; uint8_t waited; uint16_t trip, trip_max; uint32_t pressed; } A;
static void lkair_send(int type);
static uint32_t A_last;                  /* where the Brick was last time */
static int lkair_wanted(void) { return A.want; }

static void link_beat(void) { if (LS.known) { LS.at = plat_ms(); LS.on = 1; } }
static int link_wanted(uint32_t st, uint32_t d1, uint32_t d2)   /* (render) one message from the cable: 1 taken */
{
    uint32_t now = plat_ms();
    if (A.on) {                          /* the cable while the WiFi plays: the Brick on it is known by its first eight; a computer that only charges is not */
        if (st == 0xBFu && d1 >= 1u && d1 <= 8u) { LS.cc[d1 - 1u] = (uint8_t)d2; LS.got |= (uint8_t)(1u << (d1 - 1u)); if (LS.got == 0xFFu) { LS.at = now; A.want = 2; } }
        if (A.want != 2u) return 1;
    }
    if (st == 0xFEu) {                   /* its heartbeat, every 300 ms. It was away a moment, the cable in: on again */
        link_beat();
        return LS.on;
    }
    if (st == 0xBFu && d1 >= 1u && d1 <= 19u) {
        if (!LS.on && now - LS.first > 1000u) { LS.got = 0; LS.first = now; if (!LS.known) LS.cc[8] = LS.cc[9] = LS.cc[10] = 0; }
        if (LS.cc[d1 - 1u] != d2) LS.changed++;
        LS.cc[d1 - 1u] = (uint8_t)d2;
        LS.at = now;
        if (d1 <= 8u) LS.got |= (uint8_t)(1u << (d1 - 1u));
        if (!LS.on && LS.got == 0xFFu) {     /* the first eight, and they make sense: the Brick (not a mod wheel on 16) */
            uint32_t bpm = (uint32_t)LS.cc[3] << 7 | LS.cc[4];
            if (LS.cc[0] < 12u && (LS.cc[1] & 1u) && bpm >= 400u && bpm <= 2500u && LS.cc[6] >= 1u && LS.cc[6] <= 4u && LS.cc[5] < LS.cc[6]) {
                uint32_t c, k;
                for (c = 0; c < 8u; c++) for (k = 0; k < 40u; k++) LS.lamp[c][k] = 0;
                LS.on = LS.known = 1;
            }
        }
        return 1;
    }
    if (!LS.on) return 0;
    LS.at = now;
    if (st == 0xF8u) { LS.pulse++; return 1; }
    if (st == 0xFAu) { LS.pulse = 0; return 1; }
    if ((st & 0xF0u) == 0x90u && (st & 15u) < 8u && d1 < 80u) {
        volatile uint8_t *l = &LS.lamp[st & 15u][d1 >> 1];
        uint32_t v = d2 == 127u ? 15u : (d2 + 7u) >> 3, sh = (d1 & 1u) * 4u;
        if (v == 15u && d2 != 127u) v = 14u;
        *l = (uint8_t)((*l & ~(15u << sh)) | v << sh); LS.changed++;
    }
    return 1;                            /* nothing of the Brick's plays here */
}
/* the cable: a USB host on it, the bus not idle. (plat_usb_session stays when it is pulled; plat_battery knows) */
#ifdef PLAT_HOST
static int link_cable(void) { return plat_usb_alive(); }
#else
static int link_cable(void) { return plat_battery() == 4; }
#endif
static int link_on(void) { return LU.on; }
static int lamp(int ch, int n) { int v = LS.lamp[ch - 1][n >> 1] >> (n & 1) * 4 & 15; return v == 15 ? 127 : v * 8; }
static int link_playing(void) { return lamp(LC_DO, LD_PLAY) == 127; }

/* not on this network? Then on the usual ones of a home, one address at a time: the FM-1's router may hang off the one the Brick is on */
static void lkair_look(void)
{
#ifndef PLAT_HOST
    static const uint8_t NET[4] = {2, 1, 0, 178};
    static uint32_t at, last;
    uint32_t now = plat_ms(), ip;
    if (now - A.since < 900u) { at = 0; return; }
    if (at >= 8u * 254u || now - last < 4u) return;
    last = now;
    ip = 0xC0A80000u | (uint32_t)NET[at / 254u % 4u] << 8 | (at % 254u + 1u);
    if (((ip ^ plat_wifi_addr()) & 0xFFFFFF00u) == 0) { at += 254u; return; }     /* (our own: the broadcast's) */
    at++;
    A.ip = ip; lkair_send('K'); A.ip = 0;
#endif
}
static void lkair_send(int type)
{
    uint8_t b[10u + 3u * AIR_EV];
    uint32_t n = (uint16_t)(A.seq - A.ack), i;
    if (n > AIR_EV) n = AIR_EV;
    b[0] = 'S'; b[1] = 'L'; b[2] = 'K'; b[3] = '1'; b[4] = (uint8_t)type;
    b[5] = (uint8_t)A.ses; b[6] = (uint8_t)(A.ses >> 8); b[7] = (uint8_t)A.seq; b[8] = (uint8_t)(A.seq >> 8); b[9] = (uint8_t)n;
    for (i = 0; i < n; i++) { const uint8_t *e = A.ev[(A.seq - n + i) % AIR_EV]; b[10u + 3u * i] = e[0]; b[11u + 3u * i] = e[1]; b[12u + 3u * i] = e[2]; }
    A.sent = plat_ms(); A.unsent = 0;
    net_send_to(A.ip ? A.ip : net_broadcast_ip(), AIR_PORT, b, 10u + 3u * n);
}
static void lk_out(uint32_t st, int d1, int d2)   /* one message to the Brick, whichever way it is there */
{
    if (!A.on) { plat_midi_send(st >> 4 | st << 8 | (uint32_t)d1 << 16 | (uint32_t)d2 << 24, TO_USB); return; }
    if (st == 0xB7u && A.unsent) {       /* a knob on its way: one message with the whole turn */
        uint8_t *e = A.ev[(uint16_t)(A.seq - 1u) % AIR_EV];
        if (e[0] == 0xB7u && e[1] == d1) { int v = (e[2] < 64 ? e[2] : e[2] - 128) + (d2 < 64 ? d2 : d2 - 128); e[2] = (uint8_t)((v < -60 ? -60 : v > 60 ? 60 : v) & 127); return; }
    }
    { uint8_t *e = A.ev[A.seq % AIR_EV]; e[0] = (uint8_t)st; e[1] = (uint8_t)d1; e[2] = (uint8_t)d2; }
    if (A.seq == A.ack) A.pressed = plat_ms();
    A.seq++; A.unsent = 1;
    if (st != 0xB7u) lkair_send('K');      /* a key at once; a knob with the next step */
}
static void lk_send(int ch, int note, int vel)
{
    lk_out((vel ? 0x90u : 0x80u) | (uint32_t)(ch - 1), note, vel);
}
static void lk_tap(int ch, int note) { lk_send(ch, note, 100); lk_send(ch, note, 0); }
static void lk_knob(int cc, int d) { lk_out(0xB7u, cc, (d < 0 ? 128 + (d < -20 ? -20 : d) : d > 20 ? 20 : d) & 127); }

static int lk_scale(void)               /* the song's scale, as one of ours (the nearest: the most steps in common) */
{
    uint32_t m = (uint32_t)LS.cc[1] | (uint32_t)LS.cc[2] << 7;
    int s, i, best = 0, most = -1;
    for (s = 0; s < NSCALES; s++) { int c = 0; for (i = 0; i < 7; i++) c += (int)(m >> SCALE[s][i] & 1u); if (c > most) { most = c; best = s; } }
    return best;
}
static int lk_semi(int row)             /* step `row` of the song's own scale, whatever it is */
{
    uint32_t m = (uint32_t)LS.cc[1] | (uint32_t)LS.cc[2] << 7;
    int s = -1;
    while (row >= 0) { s++; if (s > 60) return 0; if (m >> (s % 12) & 1u) row--; }
    return s;
}
static void link_begin(void)
{
    uint32_t i;
    if (SQ.running && !link_playing()) lk_tap(LC_DO, LD_START);      /* it plays: the Brick plays on */
    SQ.want_stop = 1; SQ.rec = 0; pf_held = 0; mel_quiet = 1;
    ev_push(EV_PANIC, 0, 0, 0, 0, 0);
    for (i = 0; i < NKEYS; i++) LU.hch[i] = 0;
    LU.on = 1; LU.seq = 0; LU.turn = -1; LU.row = 2; LU.steps = 0; LU.say = 0; LU.told = LS.cc[18]; LU.all = LU.was_all = LS.cc[7] >> 1 & 1u;
    ui.held_white = -1; ui.full = 1;
    app_say(A.on ? "NO CABLE" : "LINKED", A.on ? "GLOBAL: ALONE AGAIN" : "THE BRICK SOUNDS");
}
static void link_end(void)
{
    uint32_t i;
    for (i = 0; i < NKEYS; i++) if (LU.hch[i]) { lk_send(LU.hch[i], LU.held[i], 0); LU.hch[i] = 0; }
    LU.on = 0; LU.steps = 0;
    pf_held = 0; ui.held_white = -1; ui.full = 1;
    app_say("ON ITS OWN", "SAME SONG");
}
static void lkair_ask(void)                /* GLOBAL, SEL: the Brick, please; again: no */
{
    if (A.want) { A.want = 0; app_say("ALONE", ""); return; }
    memset(&A, 0, sizeof A);
    A.want = 1; A.since = plat_ms(); A.ses = (uint16_t)(A.since * 40503u >> 7 | 1u);
    app_say("LOOKING", net_ready() ? "FOR THE BRICK" : "FOR THE WIFI");
}
static void lkair_rx(uint32_t ip, const uint8_t *p, uint32_t n)      /* the Brick: the song and all lights, always whole */
{
    uint32_t i, moved = 0, now = plat_ms(), bpm;
    uint16_t ack;
    if (!A.want || A.want == 2u || n < 340u || p[4] != 'S' || (uint16_t)(p[5] | p[6] << 8) != A.ses || (A.ip && ip != A.ip)) return;
    bpm = (uint32_t)p[12] << 7 | p[13];
    if (p[9] > 11u || !(p[10] & 1u) || bpm < 400u || bpm > 2500u || p[15] < 1u || p[15] > 4u || p[14] >= p[15]) return;
    ack = (uint16_t)(p[7] | p[8] << 8);
    if ((uint16_t)(A.seq - ack) <= (uint16_t)(A.seq - A.ack)) A.ack = ack;     /* (an older answer that comes late: no) */
    else if ((uint16_t)(A.seq - A.ack)) return;
    if (A.pressed && A.ack == A.seq) { A.trip = (uint16_t)(now - A.pressed); if (A.trip > A.trip_max) A.trip_max = A.trip; A.pressed = 0; }      /* there and back, for the screen reader */
    if (!A.on && LS.on) return;          /* the cable is there already */
    for (i = 0; i < 11u; i++) if (LS.cc[i] != p[9u + i]) { LS.cc[i] = p[9u + i]; moved = 1; }
    if (n >= 348u) for (i = 0; i < 8u; i++) if (LS.cc[11u + i] != p[340u + i]) { LS.cc[11u + i] = p[340u + i]; moved = 1; }
    for (i = 0; i < 320u; i++) { volatile uint8_t *l = &LS.lamp[i / 40u][i % 40u]; if (*l != p[20u + i]) { *l = p[20u + i]; moved = 1; } }
    if (moved) LS.changed++;
    A.ip = A_last = ip; A.heard = LS.at = now;
    if (!A.on) { A.on = 1; LS.got = 0; LS.on = LS.known = 1; }
}
static void lkair_step(void)               /* every pass of the main loop */
{
    uint32_t now = plat_ms();
    if (A.on && A.want != 1u) {          /* enough, or the cable took over (what is held comes up over the way it went down) */
        uint32_t i;
        for (i = 0; i < NKEYS; i++) if (LU.hch[i]) { lk_send(LU.hch[i], LU.held[i], 0); LU.hch[i] = 0; }
        lkair_send('B'); A.on = 0;
        if (A.want != 2u) { LS.on = 0; LS.known = 0; LS.got = 0; }
        A.want = 0;
        return;
    }
    if (!A.want) return;
    if (!A.on && LS.on) { A.want = 0; return; }                     /* a cable came first */
    if (A.on && now - A.heard > 2500u) { A.on = 0; A.ip = 0; LS.on = 0; LS.known = 0; LS.got = 0; A.since = now; A.ses += 2u; A.seq = A.ack = 0; }      /* gone: alone, and looking a while longer */
    if (!A.on) {
        if (!net_ready()) {              /* just switched on, it takes a while to join: that does not count */
            if (!A.waited && now - A.since > 1000u) { A.waited = 1; app_say("WAITING", "FOR THE WIFI"); }
            if (now - A.since > 60000u) { A.want = 0; app_say("NO WIFI", "HERE"); }
            return;
        }
        if (A.waited) { A.waited = 0; A.since = now; app_say("LOOKING", "FOR THE BRICK"); }
        if (now - A.since > 12000u) { A.want = 0; app_say("NO BRICK", "SLOPLER OPEN? SAME WIFI?"); return; }
        if (now - A.hello > 400u) { A.hello = now; lkair_send('K'); if (A_last) { A.ip = A_last; lkair_send('K'); A.ip = 0; } }
        lkair_look();
        return;
    }
    if (A.unsent ? now - A.sent > 12u : (uint16_t)(A.seq - A.ack) ? now - A.sent > 30u : now - A.sent > 300u) lkair_send('K');
}
static void link_step(void)              /* every frame of the main loop */
{
    uint32_t now = plat_ms(), quiet = now - LS.at;
    static uint32_t dead;
#ifndef PLAT_HOST
    { static uint32_t was; uint32_t b = link_beats; if (b != was) { was = b; if (link_cable()) { link_beat(); quiet = 0; } } }
#endif
    if (LS.on) {
        if (link_cable() || A.on) dead = now;
        if (now - dead > 300u) { LS.on = 0; LS.got = 0; LS.known = 0; }      /* the cable: the next one says it all again */
        else if (!A.on && quiet > 1500u && quiet < 0x80000000u) { LS.on = 0; LS.got = 0; }
    } else { dead = now; if (!link_cable()) LS.known = 0; }
    if (LS.on != LU.on) { if (LS.on) link_begin(); else link_end(); }
    if (!LU.on) return;
    {                                    /* the song, taken over: played on alone it goes on in it (not kept until you change something) */
        uint32_t bpm = (uint32_t)LS.cc[3] << 7 | LS.cc[4];
        if (bpm >= 400u && bpm <= 2500u) P.bpm10 = (uint16_t)bpm;
        if (LS.cc[0] < 12u) M.key = LS.cc[0];
        M.scale = (uint8_t)lk_scale();
        if ((LS.cc[7] >> 1 & 1u) != LU.was_all) LU.all = LU.was_all = LS.cc[7] >> 1 & 1u;
    }
    if (LS.changed != LU.was_change) { LU.was_change = LS.changed; ui.redraw = 1; D.vis = 1; }
}

static int lk_row(void) { return LU.role == LR_BASS ? 0 : LU.role == LR_SAMPLE ? 4 : LU.role == LR_TUNE ? 7 : LDRUM[LU.row]; }
static int lk_white_note(int w) { return LU.seq ? LROW_AT[lk_row()] + w : 36 + w; }
static int lk_white_ch(void) { return LU.seq ? LROW_CH[lk_row()] : LR_CH[LU.role]; }
static int lk_white_ok(int w) { return LU.seq || w < LR_KEYS[LU.role]; }

static int lk_rollrow(void) { return LU.role == LR_TUNE ? 4 : lk_row(); }
static int lk_roll(void) { return LROW_ROLL[lk_rollrow()]; }      /* channel 5 */
static void link_key(uint32_t k, int vel)    /* vel 0: up. What went down goes up, whatever was pressed meanwhile */
{
    int w = white_index(k), b = black_index(k);
    if (!vel) {
        LU.steps &= ~(1u << k);
        if (LU.hch[k]) { lk_send(LU.hch[k], LU.held[k], 0); LU.hch[k] = 0; }
        return;
    }
    if (b >= 0 && b < NLR) {
        LU.role = (uint8_t)b;
        if (LU.seq) app_say(LROW_NAME[lk_row()], "STEPS"); else app_say(LR_NAME[b], b == LR_TUNE ? "IN KEY" : b == LR_BASS ? "IN KEY, 8 KEYS" : b == LR_SAMPLE ? "ITS SLICES" : "THE KIT");
    } else if (b >= NLR && b < NLR + 3) {    /* a roll, in time, as long as it is held: of the drum, the 808, the sample */
        LU.hch[k] = LC_ROLL; LU.held[k] = (uint8_t)(lk_roll() + LFX[b - NLR]);
        app_say(LFX_NAME[b - NLR], LROW_NAME[lk_rollrow()]);
    } else if (b >= NLR) {
        int fx = LFX[b - NLR];
        LU.hch[k] = LC_FX; LU.held[k] = (uint8_t)(fx + (LU.all && fx != 6 ? 16 : 0));
        app_say(LFX_NAME[b - NLR], LU.all && fx != 6 ? "ON EVERYTHING" : "ON THE SAMPLE");
    } else if (w >= 0 && lk_white_ok(w)) {
        LU.hch[k] = (uint8_t)lk_white_ch(); LU.held[k] = (uint8_t)lk_white_note(w);
        if (LU.seq) LU.steps |= 1u << k;
    }
    if (LU.hch[k]) lk_send(LU.hch[k], LU.held[k], vel);
    D.vis = 1;
}
static void link_button(uint32_t b)
{
    switch (b) {
    case B_PLAY: lk_tap(LC_DO, link_playing() ? LD_STOP : LD_START); break;      /* (said outright: two hands at once mean the same) */
    case B_REC: lk_tap(LC_DO, LD_REC); app_say("RECORD", LS.cc[7] & 1u ? "OFF" : "ON: PLAY THE KEYS"); break;
    case B_SEL: lk_tap(LC_DO, LD_UNDO); app_say("UNDO", ""); break;
    case B_ENV: lk_tap(LC_DO, LD_SONG); app_say(LS.cc[7] & 4u ? "PATTERN" : "SONG", LS.cc[7] & 4u ? "THIS ONE GOES ROUND" : "ALL PATTERNS IN A ROW"); break;
    case B_EDIT: lk_tap(LC_DO, LR_PART[LU.role]); app_say(LR_NAME[LU.role], lamp(LC_DO, LR_PART[LU.role]) ? "OFF" : "ON"); break;
    case B_OCTDN: case B_OCTUP:
        if (ui.btn >> B_SAVE & 1u) {     /* SAVE held: the beat a bar longer, a copy of this one; or this one away */
            int more = b == B_OCTUP;
            if (more ? LS.cc[6] > 3u : LS.cc[6] < 2u) { app_say(more ? "FOUR BARS" : "ONE BAR", more ? "IS THE MOST" : "IS THE LEAST"); break; }
            lk_tap(LC_DO, LD_BARS + more); app_say(more ? "BAR ADDED" : "BAR AWAY", more ? "A COPY OF THIS ONE" : "SEL: BACK"); break;
        }
        if (!LU.seq && LU.role == LR_SAMPLE) { LU.say = 5; LU.told = LS.cc[18]; lk_tap(LC_DO, LD_SIZE + (b == B_OCTUP)); break; }      /* how big the slices on the keys are; the Brick says what it is now */
        if (!LU.seq) { app_say("OCTAVE", "WHEN IT PLAYS ALONE"); break; }   /* on STEPS: the bar, as alone */
        lk_tap(LC_DO, 16 + (b == B_OCTUP)); if (LS.cc[6] < 2u) app_say("ONE BAR", "SAVE + OCT: MORE"); break;
    case B_ARP: LU.role = LU.role == LR_TUNE ? LR_BASS : LR_TUNE; LU.seq = 0; app_say(LR_NAME[LU.role], "IN KEY"); break;
    case B_HOME: LU.seq = 0; app_say(LR_NAME[LU.role], "PLAY THE KEYS"); break;
    case B_SEQ:
        LU.seq = !LU.seq; app_say(LU.seq ? "STEPS" : LR_NAME[LU.role], LU.seq ? LROW_NAME[lk_row()] : "PLAY THE KEYS"); break;
    case B_FX: LU.all = !LU.all; app_say("BLACK KEYS", LU.all ? "ON EVERYTHING" : "ON THE SAMPLE"); break;
    case B_SAVE: app_say("SAVE + OCT", "BARS: MORE, LESS"); break;
    case B_GLO: if (A.on) A.want = 0; else app_say("THE CABLE", "PULL IT TO PLAY ALONE"); break;
    default: app_say("THIS ONE", "IS ON THE BRICK"); break;
    }
    ui.redraw = 1; D.vis = 1;
}
static const char *const LK_KNOB[4] = {"LOUD", "DECAY", "ROOM", "ECHO"};
static int lk_knob_ok(int i) { return LU.steps ? LU.role != LR_TUNE || i == 1 || i == 3 : i == 0 || LU.role != LR_TUNE; }
static void link_turn(int en, int d)
{
    static uint32_t last;                /* one a turn, not one a detent */
    if (LU.steps) {                      /* a step held: this hit's */
        int i = en >= EN_K1 && en <= EN_K4 ? en - EN_K1 : en == EN_SELECT ? 4 : en == EN_ALGO ? 5 : en == EN_PRESET ? 6 : -1;
        if (i < 0) return;
        if (i < 4 ? !lk_knob_ok(i) : LU.role == LR_TUNE) { app_say(LK_HIT[i], "NOT FOR THE TUNE"); return; }
        if (i == 4 && LU.role > LR_SAMPLE) { app_say("SIZE", "IS THE SAMPLE'S"); return; }
        if (i < 4) { if (LU.turn != i || plat_ms() - LU.turn_at > 900u) LU.told = LS.cc[18]; LU.turn = i; LU.dir = d; LU.turn_at = plat_ms(); }
        else { LU.say = (uint8_t)(i + 1); LU.told = LS.cc[18]; }
        lk_knob(LK_HITCC[i], i ? d * 3 : d);
        ui.redraw = 1; D.vis = 1;
        return;
    }
    if (en == EN_SELECT) {               /* the pattern, as on MELODY */
        int now = LS.cc[9] ? LS.cc[9] - 1 : LS.cc[8];
        lk_tap(LC_DO, LD_PAT + (d > 0));
        say_pattern((now + (d > 0 ? 1 : 7)) % 8, link_playing());
    } else if (en == EN_ALGO && LU.role == LR_DRUMS) {   /* which drum the steps and the rolls are */
        LU.row = (uint8_t)((LU.row + (d > 0 ? 1 : 4)) % 5); app_say(LROW_NAME[lk_row()], "STEPS AND ROLLS");
        D.vis = 1;
    } else if (en == EN_ALGO || en == EN_PRESET) {
        uint32_t was = last;
        last = plat_ms();
        if (last - was < 250u) return;
        if (en == EN_ALGO) { lk_tap(LC_DO, LD_VIBE + (d > 0)); app_say("SOUND", d > 0 ? "THE NEXT VIBE" : "THE VIBE BEFORE"); }
        else if (d > 0) { lk_tap(LC_DO, LD_IDEA); app_say("NEW IDEA", ""); }
        else { lk_tap(LC_DO, LD_UNDO); app_say("BACK", "AS IT WAS"); }
    } else if (en >= EN_K1 && en <= EN_K4) {
        int i = en - EN_K1;
        if (!lk_knob_ok(i)) app_say(LK_KNOB[i], "THE TUNE'S IS ON THE BRICK");
        else { lk_knob(40 + 10 * i + (i ? (LU.role == LR_BASS ? 2 : LU.role == LR_SAMPLE ? 3 : 1) : LR_LOUD[LU.role]), d); if (LU.turn != i || plat_ms() - LU.turn_at > 900u) LU.told = LS.cc[18]; LU.turn = i; LU.dir = d; LU.turn_at = plat_ms(); }
    }
    ui.redraw = 1;
}

static const char *lk_value(void)        /* what the Brick says it is now; 0: it did not yet */
{
    static char t[8];
    int i;
    if (LS.cc[18] == LU.told) return 0;
    for (i = 0; i < 7; i++) t[i] = (char)LS.cc[11 + i];
    t[7] = 0;
    return t;
}
/* ---- the screen: who you are, the sixteen keys and what they are, the four knobs ---- */
static uint16_t lk_col(int v, uint16_t c) { return v == 127 ? C_GO : !v ? C_LINE : shade(c, v > 60 ? 7u : v > 25 ? 5u : 3u); }
static void link_header(void)
{
    char t[16];
    cv_begin(240, HEAD_H, C_BLACK);
    cv_text(6, 4, &FONT_B, "BRICK", link_playing() ? C_GO : C_HI);
    cv_text(60, 6, &FONT_XS, link_playing() ? "PLAYS" : "STOPPED", C_GRAY);
    if (LS.cc[7] & 1u) cv_text(108, 6, &FONT_XS, "REC", C_GO);
    else if (LS.cc[7] & 4u) cv_text(108, 6, &FONT_XS, "SONG", C_HI);
    t_put(t_int(t_put(t_int(t_put(t, "BAR "), LS.cc[5] + 1), "/"), LS.cc[6]), "");
    cv_text(196 - text_w(&FONT_XS, t), 6, &FONT_XS, t, C_GRAY);
    t_fix(t, (float)P.bpm10 * 0.1f, 0);
    cv_text(236 - text_w(&FONT_B, t), 4, &FONT_B, t, C_WHITE);
    cv_blit(0, 0);
}
static void link_vis(void)
{
    char t[40], *q;
    int i;
    uint16_t c = LR_COL[LU.role];
    cv_begin(240, VIS_H, C_BLACK);
    for (i = 0; i < NLR; i++) {          /* the roles, as the first four black keys */
        int on = i == LU.role, off = !lamp(LC_DO, LR_PART[i]);
        card(4 + i * 59, 2, 55, 16, on ? C_GO : C_LINE);
        cv_text(4 + i * 59 + (55 - text_w(&FONT_XS, LR_NAME[i])) / 2, 3, &FONT_XS, LR_NAME[i], on ? C_BLACK : off ? C_DIM : LR_COL[i]);
        if (off) cv_rect(8 + i * 59, 10, 47, 1, on ? C_BLACK : C_GO);
    }
    if (LU.seq) q = t_put(t_put(t, LROW_NAME[lk_row()]), " STEPS");
    else if (LU.role <= LR_BASS) q = t_put(t_put(t_put(t, KEY_NAME[LS.cc[0] % 12u]), " "), SCALE_NAME[M.scale]);
    else q = t_put(t, LU.role == LR_SAMPLE ? "SLICES" : "THE KIT");
    (void)q;
    cv_text(6, 26, &FONT_XS, t, c);
    draw_pats(114, 26, 15, LS.cc[8], LS.cc[9] - 1, LS.cc[10] | 1u << LS.cc[8]);
    for (i = 0; i < 16; i++) {           /* the white keys: lit as the Brick has them */
        int x = 2 + i * 15, ok = lk_white_ok(i), v = ok ? lamp(lk_white_ch(), lk_white_note(i)) : 0;
        card(x, 54, 13, 34, ok ? lk_col(v, c) : C_BLACK);
        if (!ok) continue;
        if (!LU.seq && LU.role <= LR_BASS) {
            const char *n = KEY_NAME[(LS.cc[0] + (unsigned)lk_semi(i)) % 12u];
            cv_text(x + 7 - text_w(&FONT_T, n) / 2, 91, &FONT_T, n, C_GRAY);
        } else if (!LU.seq || i % 4 == 0) { t_int(t, i + 1); cv_text(x + 7 - text_w(&FONT_T, t) / 2, 91, &FONT_T, t, C_GRAY); }
    }
    cv_blit(0, VIS_Y);
}
static void link_ctx(void)
{
    cv_begin(240, 16, C_BLACK);
    if (plat_ms() < ui.msg_until) {
        draw_say();
    } else {
        cv_text(6, 1, &FONT_XS, LU.steps ? LU.role == LR_SAMPLE ? "SELECT: SIZE  ALGO: PITCH" : "THIS HIT: TURN A KNOB" : LU.seq ? "HOLD A STEP: ITS KNOBS" : LU.role == LR_SAMPLE ? "OCT: SLICE SIZE  SELECT: PATTERN" : "SELECT: PATTERN  PRESET: IDEA", C_GRAY);
        cv_text(234 - text_w(&FONT_XS, LU.all ? "FX: ALL" : "FX: SAMPLE"), 1, &FONT_XS, LU.all ? "FX: ALL" : "FX: SAMPLE", LU.all ? C_GO : C_HI);
    }
    cv_blit(0, CTX_Y);
}
static void link_controls(void)
{
    int i, lit;
    cv_begin(240, 84, C_BLACK);
    for (i = 0; i < 4; i++) {
        int x = 2 + i * 59, ok = lk_knob_ok(i);
        lit = LU.turn == i && plat_ms() - LU.turn_at < 900u;
        card(x, 4, 57, 44, lit ? C_GO : C_CARD);
        cv_text(x + 5, 6, &FONT_XS, !ok ? "" : !LU.steps ? LK_KNOB[i] : i == 3 ? (LU.role == LR_SAMPLE ? "SLICE" : LU.role == LR_DRUMS ? "SOUND" : "NOTE") : i == 1 && LU.role == LR_TUNE ? "LENGTH" : LK_HIT[i], lit ? C_BLACK : LU.steps ? C_GO : C_HI);
        if (lit) { const char *v = lk_value(); cv_text(x + 5, 24, &FONT_S, v ? v : LU.dir > 0 ? "MORE" : "LESS", C_BLACK); }
    }
    cv_text(6, 56, &FONT_T, LU.steps ? "PRESET: BACKWARDS   LET GO: DONE" : "BLACK 1-4: WHAT YOU PLAY  5-11: ROLLS, REVERSE,", C_GRAY);
    cv_text(6, 68, &FONT_T, LU.steps ? "TAP A HIT, NOTHING TURNED: IT IS GONE" : "HALF, TAPE, ECHO   SEQ: STEPS  ENV: SONG  SEL: UNDO", C_GRAY);
    cv_blit(0, CTL_Y);
}
static void link_keys(void)
{
    int i;
    cv_begin(240, 12, C_BLACK);
    for (i = 0; i < 16; i++) cv_rect(2 + i * 15, 5, 13, 7, ui.keys >> WHITE[i] & 1u ? C_GO : lk_white_ok(i) ? lk_col(lamp(lk_white_ch(), lk_white_note(i)), LR_COL[LU.role]) : C_BLACK);
    for (i = 0; i < 11; i++) {
        static const uint8_t AT[11] = {0, 1, 2, 4, 5, 7, 8, 9, 11, 12, 14};
        cv_rect(2 + AT[i] * 15 + 9, 0, 9, 4, ui.keys >> BLACK[i] & 1u || i == LU.role ? C_GO : i < NLR ? shade(LR_COL[i], 5) : GREY(104));
    }
    cv_blit(0, KEYS_Y);
}
static void link_lights(void)
{
    uint32_t b = 1u << (LU.seq ? B_SEQ : B_HOME), db = 0, kl = ui.keys, km = 0, kd = 0;
    int i;
    if (link_playing()) b |= LED_PLAY_GREEN; else db |= LED_PLAY_GREEN;
    if (LS.cc[7] & 1u) b |= 1u << B_REC;
    if (LU.all) b |= 1u << B_FX;
    if (!lamp(LC_DO, LR_PART[LU.role])) b |= 1u << B_EDIT;
    if (lamp(LC_DO, LD_UNDO)) db |= 1u << B_SEL;
    if (LS.cc[7] & 4u) b |= 1u << B_ENV;
    if (LS.cc[6] > 1u && LU.seq) db |= 1u << B_OCTDN | 1u << B_OCTUP;
    for (i = 0; i < 16; i++) {
        int v = lk_white_ok(i) ? lamp(lk_white_ch(), lk_white_note(i)) : 0;
        if (v == 127) kl |= 1u << WHITE[i]; else if (v > 25) km |= 1u << WHITE[i]; else if (v > 6) kd |= 1u << WHITE[i];
    }
    for (i = 0; i < 11; i++) {
        if (i < NLR) { if (i == LU.role) kl |= 1u << BLACK[i]; else kd |= 1u << BLACK[i]; }
        else if (i < NLR + 3) { if (lamp(LC_ROLL, lk_roll() + LFX[i - NLR]) == 127) kl |= 1u << BLACK[i]; else kd |= 1u << BLACK[i]; }
        else if (lamp(LC_FX, LFX[i - NLR] + (LU.all && i != 10 ? 16 : 0)) == 127) kl |= 1u << BLACK[i];
        else kd |= 1u << BLACK[i];
    }
    plat_lights(b, kl, db, kd, 1);
    plat_lights_mid(0, km);
}
static void link_frame(void)             /* the whole screen's round while linked (instead of the pages') */
{
    uint32_t now = plat_ms();
    static uint32_t beat, lit;
    if (ui.full) { ui.full = 0; lcd_fill(0, 0, 240, 240, C_BLACK); ui.redraw = 1; D.vis = 1; }
    if (ui.msg_until && now >= ui.msg_until) { ui.msg_until = 0; ui.redraw = 1; }
    if (LU.turn >= 0 && now - LU.turn_at >= 900u && lit) { lit = 0; ui.redraw = 1; }
    if (LU.turn >= 0 && now - LU.turn_at < 900u) lit = 1;
    if (LU.say && lk_value()) { app_say(LU.say == 5 ? "SLICE" : LK_HIT[LU.say - 1], lk_value()); LU.say = 0; LU.told = LS.cc[18]; ui.redraw = 1; }
    if (LS.cc[9]) D.vis = 1;             /* (the next pattern blinks) */
    if (LS.pulse / 24u != beat) { beat = LS.pulse / 24u; ui.redraw = 1; }
    if (D.vis) { D.vis = 0; link_vis(); link_keys(); }
    if (ui.redraw) { ui.redraw = 0; link_header(); link_ctx(); link_controls(); link_keys(); }
    link_lights();
}
