#include "DRAWSF3000.h"
#include "JOY.H"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SCR_W 320
#define SCR_H 240

static uint16_t canvas[SCR_W * SCR_H];

static void canvas_clear(uint16_t color)
{
    for (int i = 0; i < SCR_W * SCR_H; i++) {
        canvas[i] = color;
    }
}

static void canvas_fill_rect(int x, int y, int w, int h, uint16_t color)
{
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = (x + w > SCR_W) ? SCR_W : (x + w);
    int y1 = (y + h > SCR_H) ? SCR_H : (y + h);

    for (int yy = y0; yy < y1; yy++) {
        uint16_t *row = &canvas[yy * SCR_W];
        for (int xx = x0; xx < x1; xx++) {
            row[xx] = color;
        }
    }
}

static void canvas_draw_border(int x, int y, int w, int h, int thickness, uint16_t color)
{
    canvas_fill_rect(x, y, w, thickness, color);
    canvas_fill_rect(x, y + h - thickness, w, thickness, color);
    canvas_fill_rect(x, y, thickness, h, color);
    canvas_fill_rect(x + w - thickness, y, thickness, h, color);
}

int main(void)
{

    if (drawsf3000_init(SCR_W, SCR_H, 1) != 0) {
        fprintf(stderr, "Failed to init drawsf3000\n");
        return 1;
    }
    drawsf3000_osd_enable(1);

    JoyPad *pad = joy_init();
    if (!pad) {
        fprintf(stderr, "Failed to init joy\n");
        drawsf3000_shutdown();
        return 1;
    }

    const uint16_t box_colors[] = {
        RGB565(230, 57,  70),
        RGB565(42,  157, 143),
        RGB565(233, 196, 106),
        RGB565(69,  123, 157),
        RGB565(155, 93,  229),
        RGB565(244, 162, 97),
        RGB565(6,   214, 160),
        RGB565(239, 71,  111)
    };
    const int num_boxes = (int)(sizeof(box_colors) / sizeof(box_colors[0]));

    const int box_size = 76;
    const int box_gap  = 16;
    const int step     = box_size + box_gap;

    int selected = 0;
    float cam_x = 0.0f;
    int prev_left = 0, prev_right = 0;

    printf("Controls: LEFT / RIGHT to move, START + SELECT to exit\n");

    while (1) {
        joy_poll(pad);

        if (pad->start && pad->select) {
            break;
        }

        if (pad->right && !prev_right) {
            if (selected < num_boxes - 1) selected++;
        }
        if (pad->left && !prev_left) {
            if (selected > 0) selected--;
        }
        prev_left  = pad->left;
        prev_right = pad->right;

        float target_cam_x = (float)(selected * step);
        cam_x += (target_cam_x - cam_x) * 0.25f;

        canvas_clear(RGB565(24, 26, 32));

        canvas_fill_rect(0, 12, SCR_W, 4, RGB565(60, 65, 80));
        canvas_fill_rect(0, SCR_H - 16, SCR_W, 4, RGB565(60, 65, 80));

        int center_x = (SCR_W - box_size) / 2;
        int center_y = (SCR_H - box_size) / 2;

        for (int i = 0; i < num_boxes; i++) {
            int bx = center_x + (i * step) - (int)(cam_x + 0.5f);
            int by = center_y;

            if (bx + box_size < 0 || bx >= SCR_W) continue;

            canvas_fill_rect(bx, by, box_size, box_size, box_colors[i]);

            canvas_fill_rect(bx + 8, by + 8, box_size - 16, 10, RGB565(255, 255, 255));

            if (i == selected) {
                canvas_draw_border(bx - 5, by - 5, box_size + 10, box_size + 10, 3, RGB565(255, 255, 255));
            }
        }

        drawsf3000_present_from(canvas, SCR_W * 2);
    }

    joy_deinit(pad);
    drawsf3000_shutdown();
    return 0;
}
