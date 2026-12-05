#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include "JOY.H"

static volatile uint32_t *joy_key_shm = NULL;
static int shmid = -1;

JoyPad* joy_init(void) {
    JoyPad *pad = (JoyPad*)malloc(sizeof(JoyPad));
    if (!pad) return NULL;
    memset(pad, 0, sizeof(JoyPad));

    int elapsed = 0;
    while (elapsed < 2000) {
        if (access("/tmp/joy_key", F_OK) == 0)
            break;
        usleep(50000);
        elapsed += 50;
    }

    if (elapsed >= 2000) {
        free(pad);
        return NULL;
    }

    key_t key = ftok("/tmp/joy_key", 'a');
    if (key == (key_t)-1) {
        free(pad);
        return NULL;
    }

    shmid = shmget(key, 4, IPC_CREAT | 0666);
    if (shmid < 0) {
        free(pad);
        return NULL;
    }

    joy_key_shm = (volatile uint32_t*)shmat(shmid, NULL, 0);
    if (joy_key_shm == (volatile uint32_t*)-1) {
        joy_key_shm = NULL;
        shmid = -1;
        free(pad);
        return NULL;
    }

    pad->fd = 1;
    return pad;
}

void joy_poll(JoyPad *pad) {
    if (!pad || !joy_key_shm) return;

    uint32_t raw = *joy_key_shm;

    pad->select = (raw & (1u << 0))  ? 1 : 0;
    pad->start  = (raw & (1u << 3))  ? 1 : 0;

    pad->up     = (raw & (1u << 4))  ? 1 : 0;
    pad->right  = (raw & (1u << 5))  ? 1 : 0;
    pad->down   = (raw & (1u << 6))  ? 1 : 0;
    pad->left   = (raw & (1u << 7))  ? 1 : 0;

    pad->l2     = (raw & (1u << 8))  ? 1 : 0;
    pad->r2     = (raw & (1u << 9))  ? 1 : 0;
    pad->l      = (raw & (1u << 10)) ? 1 : 0;
    pad->r      = (raw & (1u << 11)) ? 1 : 0;

    pad->x      = (raw & (1u << 12)) ? 1 : 0;
    pad->a      = (raw & (1u << 13)) ? 1 : 0;
    pad->b      = (raw & (1u << 14)) ? 1 : 0;
    pad->y      = (raw & (1u << 15)) ? 1 : 0;
}

void joy_deinit(JoyPad *pad) {
    if (joy_key_shm) {
        shmdt((const void*)joy_key_shm);
        joy_key_shm = NULL;
    }
    shmid = -1;

    if (pad) {
        free(pad);
    }
}
