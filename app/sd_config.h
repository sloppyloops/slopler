/* SPDX-License-Identifier: MPL-2.0 */
/* sdcore's settings for SLOPLER (engine.h includes this from the include path): the FM-1's rate, four parts
 * mixed on one stereo out with a shared delay and reverb (the send bus), IMA samples read in place from the flash,
 * slices at marks, voices enough per part for keys played together and the rolls under them. */
#pragma once
#define SD_RATE 44100
#define SD_INSTANCES 4
#define SD_SEND_BUS 1
#define SD_VOICES 6
#define SD_IMA 1
#define SD_MARKS 1
#define SD_DELAY_MAX 24576          /* 0.56 s: the FM-1's RAM (the rolling buffer has the rest) */
#define SD_SQRTF sd_sqrtf_soft      /* no libm on the FM-1 */
/* the whole engine runs from RAM on the FM-1: out of the XIP cache's way, which the UI's code shares (measured in
 * fm1-emu's strict mode: the render's peak went from 84 % to ... of the block with it). The app calls into it
 * through PLAT_FAR (app.c: a direct call from the flash does not reach RAM) */
#ifndef PLAT_HOST
#define SD_HOT __attribute__((section(".app_ram")))
#endif
