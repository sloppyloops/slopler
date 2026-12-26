/* SPDX-License-Identifier: MPL-2.0 */
/* SLOPLER: a sampler and slicer for the FM-1. The app's half of the contract with fm1-base (device/unity.c,
 * host/plat_host.c). The sound is sdcore's engine (core/engine, built as o2 units with sd_config.h). */
#pragma once
#include <stdint.h>
#include "plat.h"

#define APP_NAME "SLOPLER"
#define APP_VERSION "0.1"
#define APP_SPLASH_RGB RGB(255, 36, 26)
#define APP_BLOCK 128u                   /* frames per audio block: 2.9 ms at 44.1 kHz */
#define APP_CANVAS_PX (240u * 104u)      /* the largest strip drawn (ui.c: the page's picture): not 240 x 144 */
#define APP_TOUCH                        /* velocity and pressure from the keys (lib/touch.h) */
#define APP_TICK                         /* 1 kHz: MIDI clock out while the sequencer runs */
#define APP_LOOP                         /* every main-loop pass: the network (net.c), not only once a frame */

/* the flash (store-safe, docs/STORE-SAFE.md): the sample pool (kit.c: 0x97000..0xB8FFF, the four parts' samples), the
 * project and the slot table just above it, and nothing at all in [0xBD000, 0xD9000): the SloppyLoops store's keep slot
 * (picker slot B), so the store kept beside SLOPLER survives every load, save and reboot. Nor in R [0xF4000, 0xFA000)
 * (SloppyLoops Boot's launcher) or the key sector 0xFF000 (read only: the SLW1 WiFi record).
 * Before 25-12 the pool ran to 0xD5FFF and the project and slots sat at 0xD8000 / 0xD6000 (inside slot B): they are
 * read from there once (app.c legacy_load) and never written there again. */
enum { OBJ_PROJECT, OBJ_PANEL, OBJ_BLE, OBJ_WIFI, OBJ_PATTERN, OBJ_SLOTS, OBJ_MELODY, OBJ_NOBJ };
#define APP_STORE_MAP {0xB9000u, 0xDC000u, 0xDE000u, 0xDA000u, 0xFC000u, 0xBB000u, 0xE5000u}   /* the tracks: the settings pair the template uses */
#define SLP_KEEP_LO 0xBD000u             /* the store's keep slot: never erased or written by SLOPLER */
#define SLP_KEEP_HI 0xD9000u
#define SLP_R_LO 0xF4000u                /* R: SloppyLoops Boot's launcher */
#define SLP_R_HI 0xFA000u
#define SLP_KEY_LO 0xFF000u              /* the key sector (SLW1 records): read only */
#define SLP_LEGACY_PROJECT 0xD8000u      /* where the project and the slot table were before (read once) */
#define SLP_LEGACY_SLOTS 0xD6000u
#define APP_WIFI_STORE                   /* the networks kept: SLOPLER's record (net.c: the site's network first) */
uint8_t *app_wifi_store(void);
void app_wifi_store_dirty(void);
#define FM1B_ERASE_SLICED 1              /* a bank erased in ~1 ms windows, the sound playing between them (net.c) */

/* the project a computer may keep as a file (companion) */
#define APP_FILE_OBJS {{OBJ_PROJECT, PLAT_FK_PROJECT, PLAT_FF_READ | PLAT_FF_WRITE, "project"}, \
                       {OBJ_PATTERN, PLAT_FK_PATTERN, PLAT_FF_READ | PLAT_FF_WRITE, "tracks"}, \
                       {OBJ_MELODY, PLAT_FK_PATTERN, PLAT_FF_READ | PLAT_FF_WRITE, "melody"}}
int app_file_busy(void);
void app_file_changed(uint32_t obj);

/* the contract: the platform calls these */
void app_init(void);
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);
void app_panic(void);
void app_ui_init(void);
void app_frame(void);
void app_input_only(void);
void app_say(const char *a, const char *b);
void app_tick(void);
void app_loop(void);

/* the host simulator's checks (host/plat_host.c "expect") */
#define APP_HOST_EXPECT
#define APP_HOST_REBOOT                  /* the simulator's reboot: the app's RAM as a power cycle leaves it (zeros) */
void app_host_reboot(void);
int app_expect(const char *what, int *got);

/* The Brick's heartbeat (0xFE, active sensing) is dropped by the USB driver before plat_midi_in: counted here, as every
 * packet comes in (its hook). The simulator's comes through plat_midi_in (link.c takes both) */
#ifndef PLAT_HOST
static volatile uint32_t link_beats;
static inline __attribute__((always_inline)) void link_raw(uint32_t pkt) { if ((pkt & 0xFF0Fu) == 0xFE0Fu) link_beats++; }
#define FELUCCA_MIDI_IN_RAW(pkt) link_raw(pkt)
#endif
