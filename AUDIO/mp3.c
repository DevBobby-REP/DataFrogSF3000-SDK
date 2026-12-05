#define DR_MP3_IMPLEMENTATION
#include "dr_mp3.h"
#include "mp3.h"
#include "resampler.h"
#include "sf3000_audio.h"

#define MP3_CHUNK_FRAMES 1152
#define OUT_BUF_FRAMES   8192

int mp3_play_file(const char *filepath, uint32_t target_rate) {
    drmp3 mp3;
    if (!drmp3_init_file(&mp3, filepath, NULL)) {
        return -1;
    }

    uint32_t out_rate = target_rate ? target_rate : mp3.sampleRate;
    if (target_rate == 0) {
        sf3000_audio_init(out_rate, 2, 70);
    }

    audio_resampler_t resampler;
    resampler_init(&resampler, mp3.sampleRate, (uint8_t)mp3.channels, out_rate);

    int16_t in_buf[MP3_CHUNK_FRAMES * 2];
    int16_t out_buf[OUT_BUF_FRAMES * 2];

    while (1) {
        drmp3_uint64 frames_read = drmp3_read_pcm_frames_s16(&mp3, MP3_CHUNK_FRAMES, in_buf);
        if (frames_read == 0) break;

        size_t out_frames = resampler_process(&resampler, in_buf, (size_t)frames_read,
                                              out_buf, OUT_BUF_FRAMES);
        if (out_frames > 0) {
            sf3000_audio_write(out_buf, out_frames);
        }
    }

    drmp3_uninit(&mp3);
    return 0;
}
