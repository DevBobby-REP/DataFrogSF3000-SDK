#include "DRIVERS"

#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define SCR_W 320
#define SCR_H 240
#define SAMPLE_RATE 44100

static uint16_t canvas[SCR_W * SCR_H];

typedef struct {
    char ch;
    uint8_t rows[8];
} Glyph8x8;

static const Glyph8x8 FONT_8X8[] = {
    {' ', {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}},
    {':', {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x00}},
    {'[', {0x3C,0x30,0x30,0x30,0x30,0x30,0x3C,0x00}},
    {']', {0x3C,0x0C,0x0C,0x0C,0x0C,0x0C,0x3C,0x00}},
    {'+', {0x00,0x18,0x18,0x7E,0x18,0x18,0x00,0x00}},
    {'A', {0x18,0x3C,0x66,0x66,0x7E,0x66,0x66,0x00}},
    {'C', {0x3C,0x66,0x60,0x60,0x60,0x66,0x3C,0x00}},
    {'E', {0x7E,0x60,0x60,0x7C,0x60,0x60,0x7E,0x00}},
    {'F', {0x7E,0x60,0x60,0x7C,0x60,0x60,0x60,0x00}},
    {'I', {0x3C,0x18,0x18,0x18,0x18,0x18,0x3C,0x00}},
    {'L', {0x60,0x60,0x60,0x60,0x60,0x60,0x7E,0x00}},
    {'N', {0x66,0x76,0x7E,0x7E,0x6E,0x66,0x66,0x00}},
    {'O', {0x3C,0x66,0x66,0x66,0x66,0x66,0x3C,0x00}},
    {'P', {0x7C,0x66,0x66,0x7C,0x60,0x60,0x60,0x00}},
    {'R', {0x7C,0x66,0x66,0x7C,0x6C,0x66,0x66,0x00}},
    {'S', {0x3C,0x66,0x60,0x3C,0x06,0x66,0x3C,0x00}},
    {'T', {0x7E,0x18,0x18,0x18,0x18,0x18,0x18,0x00}},
    {'X', {0x66,0x66,0x3C,0x18,0x3C,0x66,0x66,0x00}},
    {'a', {0x00,0x00,0x3C,0x06,0x3E,0x66,0x3E,0x00}},
    {'b', {0x60,0x60,0x7C,0x66,0x66,0x66,0x7C,0x00}},
    {'c', {0x00,0x00,0x3C,0x66,0x60,0x66,0x3C,0x00}},
    {'e', {0x00,0x00,0x3C,0x66,0x7E,0x60,0x3C,0x00}},
    {'g', {0x00,0x00,0x3E,0x66,0x66,0x3E,0x06,0x3C}},
    {'i', {0x18,0x00,0x38,0x18,0x18,0x18,0x3C,0x00}},
    {'l', {0x38,0x18,0x18,0x18,0x18,0x18,0x3C,0x00}},
    {'m', {0x00,0x00,0x6C,0x7E,0x6A,0x62,0x62,0x00}},
    {'n', {0x00,0x00,0x7C,0x66,0x66,0x66,0x66,0x00}},
    {'o', {0x00,0x00,0x3C,0x66,0x66,0x66,0x3C,0x00}},
    {'s', {0x00,0x00,0x3E,0x60,0x3C,0x06,0x7C,0x00}},
    {'t', {0x18,0x18,0x7E,0x18,0x18,0x18,0x0E,0x00}},
    {'u', {0x00,0x00,0x66,0x66,0x66,0x66,0x3E,0x00}},
};

static const uint8_t *find_glyph(char c)
{
    size_t n = sizeof(FONT_8X8) / sizeof(FONT_8X8[0]);
    for (size_t i = 0; i < n; i++) {
        if (FONT_8X8[i].ch == c) return FONT_8X8[i].rows;
    }
    return FONT_8X8[0].rows;
}

static void canvas_clear(uint16_t color)
{
    for (int i = 0; i < SCR_W * SCR_H; i++) canvas[i] = color;
}

static void canvas_fill_rect(int x, int y, int w, int h, uint16_t color)
{
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = (x + w > SCR_W) ? SCR_W : (x + w);
    int y1 = (y + h > SCR_H) ? SCR_H : (y + h);
    for (int yy = y0; yy < y1; yy++) {
        uint16_t *row = &canvas[yy * SCR_W];
        for (int xx = x0; xx < x1; xx++) row[xx] = color;
    }
}

static void canvas_draw_border(int x, int y, int w, int h, int t, uint16_t color)
{
    canvas_fill_rect(x, y, w, t, color);
    canvas_fill_rect(x, y + h - t, w, t, color);
    canvas_fill_rect(x, y, t, h, color);
    canvas_fill_rect(x + w - t, y, t, h, color);
}

static void canvas_draw_text(int x, int y, const char *str, int scale, uint16_t color)
{
    int cx = x;
    for (const char *p = str; *p; p++) {
        const uint8_t *rows = find_glyph(*p);
        for (int r = 0; r < 8; r++) {
            uint8_t bits = rows[r];
            for (int c = 0; c < 8; c++) {
                if (bits & (0x80 >> c)) {
                    canvas_fill_rect(cx + c * scale, y + r * scale, scale, scale, color);
                }
            }
        }
        cx += 8 * scale;
    }
}

static int text_width(const char *str, int scale)
{
    return (int)strlen(str) * 8 * scale;
}

static atomic_int g_music_enabled = 0;
static atomic_int g_audio_running = 1;
static atomic_int g_current_note  = 0;

static void *audio_thread_fn(void *arg)
{
    (void)arg;

    const uint32_t notes[] = {
        262, 330, 392, 494,  523, 494, 392, 330,
        220, 262, 330, 392,  440, 392, 330, 262,
        175, 220, 262, 330,  349, 330, 262, 220,
        196, 247, 294, 349,  392, 349, 294, 247
    };
    const int num_notes = (int)(sizeof(notes) / sizeof(notes[0]));
    const size_t chunk_frames = 512;
    int16_t buf[512 * 2];

    uint32_t phase = 0;
    uint32_t sample_counter = 0;
    const uint32_t note_len = SAMPLE_RATE / 6;
    int note_idx = 0;

    while (atomic_load(&g_audio_running)) {
        if (!atomic_load(&g_music_enabled)) {
            memset(buf, 0, sizeof(buf));
            sf3000_audio_write(buf, chunk_frames);
            usleep(5000);
            continue;
        }

        for (size_t i = 0; i < chunk_frames; i++) {
            uint32_t freq = notes[note_idx];
            uint32_t step = (uint32_t)(((uint64_t)freq << 32) / SAMPLE_RATE);
            phase += step;

            uint32_t pos = sample_counter % note_len;
            int32_t env = 6000 - (int32_t)((pos * 4500) / note_len);
            if (env < 800) env = 800;

            int16_t val = (phase < 0x40000000U) ? (int16_t)env : (int16_t)(-env);
            buf[i * 2 + 0] = val;
            buf[i * 2 + 1] = val;

            sample_counter++;
            if (sample_counter % note_len == 0) {
                note_idx = (note_idx + 1) % num_notes;
                atomic_store(&g_current_note, note_idx);
            }
        }

        sf3000_audio_write(buf, chunk_frames);
    }
    return NULL;
}

int main(void)
{
    if (drawsf3000_init(SCR_W, SCR_H, 1) != 0) {
        fprintf(stderr, "Failed to init video\n");
        return 1;
    }
    drawsf3000_osd_enable(1);

    if (sf3000_audio_init(SAMPLE_RATE, 2, 75) != 0) {
        fprintf(stderr, "Failed to init audio\n");
        drawsf3000_shutdown();
        return 1;
    }

    JoyPad *pad = joy_init();
    if (!pad) {
        fprintf(stderr, "Failed to init joy\n");
        sf3000_audio_deinit();
        drawsf3000_shutdown();
        return 1;
    }

    pthread_t audio_tid;
    pthread_create(&audio_tid, NULL, audio_thread_fn, NULL);

    int prev_a = 0;
    int pulse_frames = 0;

    while (1) {
        joy_poll(pad);

        if (pad->start && pad->select) {
            break;
        }

        if (pad->a && !prev_a) {
            int next_state = !atomic_load(&g_music_enabled);
            atomic_store(&g_music_enabled, next_state);
            pulse_frames = 6;
        }
        prev_a = pad->a;

        int is_on = atomic_load(&g_music_enabled);
        int anim = (pulse_frames > 0) ? 2 : 0;
        if (pulse_frames > 0) pulse_frames--;

        canvas_clear(RGB565(20, 22, 28));

        int card_w = 276 - anim * 2;
        int card_h = 124 - anim * 2;
        int card_x = (SCR_W - card_w) / 2;
        int card_y = (SCR_H - card_h) / 2 - 8;

        uint16_t card_bg     = is_on ? RGB565(32, 92, 74)   : RGB565(42, 46, 58);
        uint16_t card_border = is_on ? RGB565(80, 240, 175) : RGB565(130, 140, 165);

        canvas_fill_rect(card_x + 4, card_y + 4, card_w, card_h, RGB565(12, 13, 17));

        canvas_fill_rect(card_x, card_y, card_w, card_h, card_bg);
        canvas_draw_border(card_x, card_y, card_w, card_h, 3, card_border);

        const char *title = "Enable test music";
        int tx = (SCR_W - text_width(title, 2)) / 2;
        canvas_draw_text(tx, card_y + 24, title, 2, RGB565(255, 255, 255));

        const char *status_txt = is_on ? "[A] STATUS: ON" : "[A] STATUS: OFF";
        int sx = (SCR_W - text_width(status_txt, 1)) / 2;
        canvas_draw_text(sx, card_y + 62, status_txt, 1,
                         is_on ? RGB565(120, 255, 190) : RGB565(190, 198, 215));

        int note = atomic_load(&g_current_note);
        for (int b = 0; b < 8; b++) {
            int bar_w = 18;
            int bar_x = card_x + 36 + b * 26;
            int bar_h = is_on ? (6 + (((note + b * 3) % 5) * 4)) : 4;
            int bar_y = card_y + card_h - 14 - bar_h;
            uint16_t bar_col = is_on ? RGB565(100, 250, 185) : RGB565(75, 82, 98);
            canvas_fill_rect(bar_x, bar_y, bar_w, bar_h, bar_col);
        }

        const char *exit_txt = "START+SELECT: EXIT";
        canvas_draw_text((SCR_W - text_width(exit_txt, 1)) / 2, SCR_H - 18,
                         exit_txt, 1, RGB565(110, 118, 135));

        drawsf3000_present_from(canvas, SCR_W * 2);
    }

    atomic_store(&g_audio_running, 0);
    pthread_join(audio_tid, NULL);

    joy_deinit(pad);
    sf3000_audio_deinit();
    drawsf3000_shutdown();
    return 0;
}
