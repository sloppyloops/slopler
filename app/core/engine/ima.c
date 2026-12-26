// IMA ADPCM with checkpoints (ima.h).
#include "engine.h"

const int16_t sd_ima_steps[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88,
    97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658,
    724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660,
    4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818,
    18500, 20350, 22385, 24623, 27086, 29794, 32767,
};
const int8_t sd_ima_index[16] = {-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8};

// n samples from sample `from` on (any position: from the checkpoint of its block); past the end
// the last sample repeats
SD_HOT void sd_ima_decode(const uint8_t *nib, const uint8_t *ckpt, uint32_t len, uint32_t from, uint32_t n, int16_t *out) {
    uint32_t k = 0;
    if (from < len) {
        uint32_t b = from / SD_IMA_BLOCK, i = b * SD_IMA_BLOCK;
        const uint8_t *c = ckpt + 4u * b;
        int pred = (int16_t)(c[0] | c[1] << 8), index = c[2] > 88 ? 88 : c[2];
        for (; i < from; i++) sd_ima_step(&pred, &index, nib[i >> 1] >> (4 * (i & 1)) & 15u);
        for (; k < n && i < len; k++, i++) out[k] = (int16_t)sd_ima_step(&pred, &index, nib[i >> 1] >> (4 * (i & 1)) & 15u);
    }
    for (int16_t last = k ? out[k - 1] : 0; k < n; k++) out[k] = last;
}

// sample i and the one after it (the last sample for the last), for interpolation: one block decoded
// at most, and kept in c
SD_HOT void sd_ima_pair(const uint8_t *nib, const uint8_t *ckpt, uint32_t len, sd_ima_cache *c, uint32_t i, int16_t *x0, int16_t *x1) {
    uint32_t b = i / SD_IMA_BLOCK;
    if (c->src != nib || c->block != b) {
        sd_ima_decode(nib, ckpt, len, b * SD_IMA_BLOCK, SD_IMA_BLOCK + 1, c->buf);
        c->src = nib; c->block = b;
    }
    uint32_t o = i - b * SD_IMA_BLOCK;
    *x0 = c->buf[o];
    *x1 = c->buf[o + 1];
}
