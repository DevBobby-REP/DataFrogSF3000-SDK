#ifndef READER_WAV_H
#define READER_WAV_H

#include <stdint.h>

int wav_play_file(const char *filepath, uint32_t target_rate);

#endif
