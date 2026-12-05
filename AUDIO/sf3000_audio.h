#ifndef SF3000_AUDIO_H
#define SF3000_AUDIO_H

#include <stdint.h>
#include <stddef.h>

int     sf3000_audio_init(uint32_t sample_rate, uint8_t channels, uint8_t default_volume);

int     sf3000_audio_write(const int16_t *samples, size_t frames);

void    sf3000_audio_set_volume(uint8_t volume);

uint8_t sf3000_audio_get_volume(void);

void    sf3000_audio_deinit(void);

#endif
