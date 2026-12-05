#include "resampler.h"

void resampler_init(audio_resampler_t *r, uint32_t in_rate, uint8_t in_channels, uint32_t out_rate) {
    r->in_rate = in_rate ? in_rate : 48000;
    r->out_rate = out_rate ? out_rate : 48000;
    r->in_channels = (in_channels == 1) ? 1 : 2;
    r->step = (uint32_t)(((uint64_t)r->in_rate << 16) / r->out_rate);
    r->pos = 0;
    r->prev_l = 0;
    r->prev_r = 0;
    r->has_prev = 0;
}

size_t resampler_process(audio_resampler_t *r, const int16_t *in, size_t in_frames,
                         int16_t *out_stereo, size_t max_out_frames) {
    if (!in || in_frames == 0 || !out_stereo || max_out_frames == 0) return 0;

    if (r->in_rate == r->out_rate && r->in_channels == 2) {
        size_t n = (in_frames < max_out_frames) ? in_frames : max_out_frames;
        for (size_t i = 0; i < n * 2; i++) {
            *(out_stereo + i) = *(in + i);
        }
        return n;
    }

    size_t out_count = 0;

    if (r->has_prev) {
        int32_t l1 = *in;
        int32_t r1 = (r->in_channels == 1) ? *in : *(in + 1);

        while (r->pos < (1U << 16) && out_count < max_out_frames) {
            uint32_t frac = (r->pos & 0xFFFF) >> 8;
            *(out_stereo + out_count * 2)     = (int16_t)(r->prev_l + (((l1 - r->prev_l) * (int32_t)frac) >> 8));
            *(out_stereo + out_count * 2 + 1) = (int16_t)(r->prev_r + (((r1 - r->prev_r) * (int32_t)frac) >> 8));
            out_count++;
            r->pos += r->step;
        }
        if (r->pos >= (1U << 16)) {
            r->pos -= (1U << 16);
        } else {
            return out_count;
        }
    }

    uint32_t body_limit = (uint32_t)((in_frames - 1) << 16);
    while (r->pos < body_limit && out_count < max_out_frames) {
        uint32_t idx = r->pos >> 16;
        uint32_t frac = (r->pos & 0xFFFF) >> 8;

        int32_t l0, r0, l1, r1;
        if (r->in_channels == 1) {
            l0 = r0 = *(in + idx);
            l1 = r1 = *(in + idx + 1);
        } else {
            l0 = *(in + idx * 2);
            r0 = *(in + idx * 2 + 1);
            l1 = *(in + (idx + 1) * 2);
            r1 = *(in + (idx + 1) * 2 + 1);
        }

        *(out_stereo + out_count * 2)     = (int16_t)(l0 + (((l1 - l0) * (int32_t)frac) >> 8));
        *(out_stereo + out_count * 2 + 1) = (int16_t)(r0 + (((r1 - r0) * (int32_t)frac) >> 8));

        out_count++;
        r->pos += r->step;
    }

    r->pos -= body_limit;
    if (r->in_channels == 1) {
        r->prev_l = r->prev_r = *(in + in_frames - 1);
    } else {
        r->prev_l = *(in + (in_frames - 1) * 2);
        r->prev_r = *(in + (in_frames - 1) * 2 + 1);
    }
    r->has_prev = 1;

    return out_count;
}
