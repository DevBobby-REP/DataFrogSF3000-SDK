#define DR_WAV_IMPLEMENTATION
#include "dr_wav.h"
#include "wav.h"
#include "resampler.h"
#include "sf3000_audio.h"

#define CHUNK_FRAMES 1024

int wav_play_file(const char *filepath, uint32_t target_rate) {
    drwav wav;
    if (!drwav_init_file(&wav, filepath, NULL)) {
        return -1;
    }

    if (target_rate == 0) target_rate = 44100;

    audio_resampler_t resampler;
    resampler_init(&resampler, wav.sampleRate, (uint8_t)wav.channels, target_rate);

    int16_t in_buf[CHUNK_FRAMES * 2];
    int16_t out_buf[CHUNK_FRAMES * 4];

    while (1) {
        drwav_uint64 frames_read = drwav_read_pcm_frames_s16(&wav, CHUNK_FRAMES, in_buf);
        if (frames_read == 0) break;

        size_t out_frames = resampler_process(&resampler, in_buf, (size_t)frames_read,
                                              out_buf, CHUNK_FRAMES * 4);
        if (out_frames > 0) {
            sf3000_audio_write(out_buf, out_frames);
        }
    }

    drwav_uninit(&wav);
    return 0;
}
