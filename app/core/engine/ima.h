// IMA ADPCM samples with checkpoints: 4 bits a sample, read in place (the FM-1 plays them straight
// from its flash, XIP), any position reached by decoding at most one block.
//
// Layout (all little-endian), built by tools/sdpack.py and checked by tests/ima_test.c:
//   nibbles   len samples, two per byte, the first sample in the low nibble
//   ckpt      one 4-byte checkpoint per SD_IMA_BLOCK samples: int16 the predictor *before* the block's
//             first sample, uint8 the step index, uint8 0; checkpoint 0 is (0, 0)
// A voice keeps the block it reads decoded (SD_IMA_BLOCK + 1 samples: the next block's first too, so
// interpolation across a block's end never decodes twice).
#ifndef SD_IMA_H
#define SD_IMA_H
#include <stdint.h>

#define SD_IMA_BLOCK 128

typedef struct {
    const uint8_t *src;                     // the sample whose block buf holds (0: none)
    uint32_t block;
    int16_t buf[SD_IMA_BLOCK + 1];
} sd_ima_cache;

// one sample's step: the predictor and index advanced by nibble n (the standard IMA tables)
static inline __attribute__((always_inline)) int sd_ima_step(int *pred, int *index, unsigned n);
void sd_ima_pair(const uint8_t *nib, const uint8_t *ckpt, uint32_t len, sd_ima_cache *c, uint32_t i, int16_t *x0, int16_t *x1);
void sd_ima_decode(const uint8_t *nib, const uint8_t *ckpt, uint32_t len, uint32_t from, uint32_t n, int16_t *out);

extern const int16_t sd_ima_steps[89];
extern const int8_t sd_ima_index[16];
static inline __attribute__((always_inline)) int sd_ima_step(int *pred, int *index, unsigned n) {
    int step = sd_ima_steps[*index], d = step >> 3;
    if (n & 4) d += step;
    if (n & 2) d += step >> 1;
    if (n & 1) d += step >> 2;
    int p = *pred + ((n & 8) ? -d : d);
    p = p < -32768 ? -32768 : p > 32767 ? 32767 : p;
    int ix = *index + sd_ima_index[n & 15];
    *index = ix < 0 ? 0 : ix > 88 ? 88 : ix;
    *pred = p;
    return p;
}
#endif
