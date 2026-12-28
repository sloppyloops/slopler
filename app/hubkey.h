/* SPDX-License-Identifier: MPL-2.0 */
/* The loop hub's public key (docs/LOOPHUB.md "Trust"): what every answer's Ed25519 signature is checked with.
 * This is the DEV key (tools/hubkey-dev.txt, a test key whose seed is public on purpose: the tests, the emulator, a local
 * hub). A release build names the production key with -DHUB_KEY_PROD="{0x..,...}" (its seed lives only in hub-api's
 * LOOPS_DEVICE_KEY on the server; the build refuses a release without it once the hub goes live: see REPORT.md). */
/* A release: its branch commits app/hubkey-prod.h (`#define HUB_KEY_PROD {0x.., ...}`, the PUBLIC key of hub-api's
 * LOOPS_DEVICE_KEY; preview-hubs/slopler/README.md has the steps). Device builds take it when it is there; the host
 * simulator (the tests, against the dev key) never does. main never carries the file: dev and emulator builds stay on
 * the dev key. */
#if !defined(HUB_KEY_PROD) && !defined(PLAT_HOST) && defined(__has_include)
#if __has_include("hubkey-prod.h")
#include "hubkey-prod.h"
#endif
#endif
#ifdef HUB_KEY_PROD
static const uint8_t HUB_KEY[32] = HUB_KEY_PROD;
#else
static const uint8_t HUB_KEY[32] = {0x74, 0x05, 0x15, 0x8c, 0x60, 0xc5, 0x24, 0x90, 0x65, 0x9c, 0xe4, 0x95, 0x5a, 0x0e, 0xf5, 0xbf, 0xb9, 0xe9, 0xc0, 0x2b, 0x4f, 0xc2, 0xe8, 0x67, 0x5b, 0x27, 0xce, 0x28, 0xed, 0x15, 0xaa, 0xfc};
#endif
