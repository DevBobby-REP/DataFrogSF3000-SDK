#ifndef DRAWSF3000_H
#define DRAWSF3000_H

#include <stdint.h>

#define DRAW_WIDTH  854
#define DRAW_HEIGHT 480

#define RGB565(r, g, b) \
    ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | (((b) & 0xF8) >> 3)))

int       drawsf3000_init(int width, int height, int use_vsync);
void      drawsf3000_shutdown(void);

uint16_t *drawsf3000_get_buffer(void);
void      drawsf3000_clear(uint16_t color);
void      drawsf3000_pixel(int x, int y, uint16_t color);
void      drawsf3000_fill_rect(int x, int y, int w, int h, uint16_t color);

int       drawsf3000_present(void);
int       drawsf3000_present_from(const void *src_rgb565, int src_pitch_bytes);

int       drawsf3000_osd_enable(int enable);
int       drawsf3000_set_backlight(int value);

#endif
