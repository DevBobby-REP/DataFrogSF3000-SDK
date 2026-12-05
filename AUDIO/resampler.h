#ifndef RESAMPLER_H
#define RESAMPLER_H

#include <stdint.h>
#include <stddef.h>

typedef struct {
    uint32_t in_rate;
    uint32_t out_rate;
    uint8_t  in_channels;
    uint32_t step;      /* Fixed-point 16.16 */
    uint32_t pos;
    int16_t  prev_l;
    int16_t  prev_r;
    int      has_prev;
} audio_resampler_t;

void   resampler_init(audio_resampler_t *r, uint32_t in_rate, uint8_t in_channels, uint32_t out_rate);
size_t resampler_process(audio_resampler_t *r, const int16_t *in, size_t in_frames,
                         int16_t *out_stereo, size_t max_out_frames);

#endif
