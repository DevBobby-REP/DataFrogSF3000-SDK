#ifndef JOY_H
#define JOY_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int fd;

    int up;
    int down;
    int left;
    int right;

    int a;
    int b;
    int x;
    int y;

    int l;      // L / L1
    int r;      // R / R1
    int l2;
    int r2;

    int select;
    int start;
} JoyPad;

JoyPad* joy_init(void);
void joy_poll(JoyPad *pad);
void joy_deinit(JoyPad *pad);

#ifdef __cplusplus
}
#endif

#endif // JOY_H
