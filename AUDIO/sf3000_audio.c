#include "sf3000_audio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>

#define PATH_VOL_CONFIG     "/mnt/sdcard"
#define VOL_CONFIG_FILE     PATH_VOL_CONFIG "/volume.vConfig"

#define AUDDEC_INIT         0x82780301
#define AUDDEC_START        0x20000304
#define AUDDEC_GET_EOS      0x40040308

#define SND_SET_VOLUME      0x8001080b
#define SND_GET_VOLUME      0x4001080c
#define SND_UNMUTE_START    0x2000080f

struct auddec_pkt_hdr {
    uint32_t magic;
    uint32_t pts_low;
    uint32_t size;
    uint32_t pts_high;
};

static int g_aud_fd = -1;
static uint8_t g_channels = 2;
static uint32_t g_sample_rate = 48000;
static uint64_t g_start_us = 0;
static uint64_t g_total_frames = 0;
static int g_cached_volume = -1;
static uint64_t g_last_poll_us = 0;

static void ensure_dir_exists(const char *path) {
    char tmp[256];
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0777);
            *p = '/';
        }
    }
    mkdir(tmp, 0777);
}

static void save_volume_config(uint8_t volume) {
    ensure_dir_exists(PATH_VOL_CONFIG);

    FILE *f = fopen(VOL_CONFIG_FILE, "wb");
    if (!f) {
        fprintf(stderr, "[sf3000_audio] ERROR write %s: %s\n", VOL_CONFIG_FILE, strerror(errno));
        return;
    }

    fprintf(f, "Volume=%u\n", (unsigned int)volume);
    fflush(f);
    int fd = fileno(f);
    if (fd >= 0) fsync(fd);
    fclose(f);

    int raw_fd = open(VOL_CONFIG_FILE, O_RDONLY);
    if (raw_fd >= 0) {
        fsync(raw_fd);
        close(raw_fd);
    }
    sync();
}

static int load_volume_config(uint8_t *out_vol) {
    FILE *f = fopen(VOL_CONFIG_FILE, "rb");
    if (!f) return -1;

    char line[64];
    int found = 0;
    while (fgets(line, sizeof(line), f)) {
        int val = 0;
        if (sscanf(line, "Volume = %d", &val) == 1 || sscanf(line, "Volume=%d", &val) == 1) {
            if (val < 0) val = 0;
            if (val > 100) val = 100;
            *out_vol = (uint8_t)val;
            found = 1;
            break;
        }
    }
    fclose(f);
    return found ? 0 : -1;
}

static uint64_t now_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)(ts.tv_nsec / 1000);
}

static void gpio_amp_set(int enable) {
    int fd = open("/dev/mem", O_RDWR | O_SYNC);
    if (fd < 0) return;

    void *map = mmap(NULL, 0x2020, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0x18800000);
    close(fd);
    if (map == MAP_FAILED) return;

    uint8_t *base = (uint8_t *)map;
    volatile uint32_t *ctrl = (volatile uint32_t *)(base + 0x44);
    volatile uint8_t *pinmux = (volatile uint8_t *)(base + 0x4a0);

    for (uint32_t pin = 8; pin <= 9; pin++) {
        *(pinmux + pin) = 0;
        *(ctrl + 5) |= (1U << pin);
        if (enable) *(ctrl + 4) |= (1U << pin);
        else        *(ctrl + 4) &= ~(1U << pin);
    }

    munmap(map, 0x2020);
}

static int write_all(int fd, const void *buf, size_t len) {
    const uint8_t *ptr = (const uint8_t *)buf;
    size_t written = 0;
    while (written < len) {
        ssize_t ret = write(fd, ptr + written, len - written);
        if (ret < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                usleep(5000);
                continue;
            }
            return -1;
        }
        written += ret;
    }
    return 0;
}

static void apply_hw_volume(uint8_t volume) {
    if (volume > 100) volume = 100;
    int snd_fd = open("/dev/sndC0i2so", O_WRONLY);
    if (snd_fd >= 0) {
        ioctl(snd_fd, SND_SET_VOLUME, &volume);
        ioctl(snd_fd, SND_UNMUTE_START, 0);
        close(snd_fd);
    }
}

static void sync_hw_volume_if_changed(void) {
    int snd_fd = open("/dev/sndC0i2so", O_RDONLY);
    if (snd_fd < 0) return;

    uint8_t hw_vol = 255;
    if (ioctl(snd_fd, SND_GET_VOLUME, &hw_vol) == 0 && hw_vol <= 100) {
        if (g_cached_volume != (int)hw_vol) {
            g_cached_volume = (int)hw_vol;
            save_volume_config(hw_vol);
        }
    }
    close(snd_fd);
}

void sf3000_audio_set_volume(uint8_t volume) {
    if (volume > 100) volume = 100;
    apply_hw_volume(volume);

    if (g_cached_volume != (int)volume) {
        g_cached_volume = (int)volume;
        save_volume_config(volume);
    }
}

uint8_t sf3000_audio_get_volume(void) {
    sync_hw_volume_if_changed();
    if (g_cached_volume >= 0) {
        return (uint8_t)g_cached_volume;
    }
    uint8_t vol = 75;
    if (load_volume_config(&vol) == 0) {
        g_cached_volume = (int)vol;
        return vol;
    }
    return 75;
}

int sf3000_audio_init(uint32_t sample_rate, uint8_t channels, uint8_t default_volume) {
    if (g_aud_fd >= 0) sf3000_audio_deinit();

    g_channels = (channels == 1) ? 1 : 2;
    g_sample_rate = sample_rate ? sample_rate : 48000;
    g_start_us = 0;
    g_total_frames = 0;
    g_last_poll_us = 0;

    gpio_amp_set(1);

    g_aud_fd = open("/dev/auddec", O_RDWR);
    if (g_aud_fd < 0) return -1;

    uint8_t cfg[0x278];
    memset(cfg, 0, sizeof(cfg));
    cfg[0x02] = 0x10;
    cfg[0x03] = g_channels;
    *(uint32_t *)(cfg + 0x04) = 0x00010000;
    *(uint32_t *)(cfg + 0x0c) = g_sample_rate;
    *(uint32_t *)(cfg + 0x18) = 1;
    *(uint32_t *)(cfg + 0x1c) = 100;
    *(uint32_t *)(cfg + 0x240) = 0;
    *(uint32_t *)(cfg + 0x244) = 100;

    if (ioctl(g_aud_fd, AUDDEC_INIT, cfg) != 0) {
        close(g_aud_fd);
        g_aud_fd = -1;
        return -1;
    }

    ioctl(g_aud_fd, AUDDEC_START, 0);

    uint8_t active_vol = (default_volume > 100) ? 100 : default_volume;
    if (load_volume_config(&active_vol) != 0) {
        save_volume_config(active_vol);
    }
    g_cached_volume = (int)active_vol;
    apply_hw_volume(active_vol);

    return 0;
}

int sf3000_audio_write(const int16_t *samples, size_t frames) {
    if (g_aud_fd < 0 || !samples || frames == 0) return -1;

    uint64_t t = now_us();
    if (g_start_us == 0) {
        g_start_us = t;
    }

    if (t - g_last_poll_us > 500000ULL) {
        g_last_poll_us = t;
        sync_hw_volume_if_changed();
    }

    uint64_t played_audio_us = (g_total_frames * 1000000ULL) / g_sample_rate;
    uint64_t elapsed_real_us = t - g_start_us;

    if (played_audio_us > elapsed_real_us + 250000ULL) {
        usleep((useconds_t)(played_audio_us - elapsed_real_us - 250000ULL));
    }

    size_t bytes = frames * g_channels * sizeof(int16_t);
    struct auddec_pkt_hdr hdr = {
        .magic    = 0xffffffff,
        .pts_low  = 0,
        .size     = (uint32_t)(bytes & 0x3fffffff),
        .pts_high = 0
    };

    if (write_all(g_aud_fd, &hdr, sizeof(hdr)) < 0) return -1;
    if (write_all(g_aud_fd, samples, bytes) < 0) return -1;

    g_total_frames += frames;
    return 0;
}

void sf3000_audio_deinit(void) {
    sync_hw_volume_if_changed();
    if (g_aud_fd >= 0) {
        struct auddec_pkt_hdr eos = { 0, 0, 0x80000000, 0 };
        write_all(g_aud_fd, &eos, sizeof(eos));

        uint32_t eos_done = 0;
        for (int i = 0; i < 40; i++) {
            if (ioctl(g_aud_fd, AUDDEC_GET_EOS, &eos_done) == 0 && eos_done != 0) break;
            usleep(30000);
        }
        close(g_aud_fd);
        g_aud_fd = -1;
    }
}
