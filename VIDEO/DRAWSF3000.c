#include "DRAWSF3000.h"

#include <dlfcn.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/cachectl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#define LOG(fmt, ...) do { \
    fprintf(stderr, "[sf3000] " fmt "\n", ##__VA_ARGS__); \
    fflush(stderr); \
} while (0)

#define IOCTL_DIS_GET_SCREEN_INFO  0xc00c0e0cU
#define IOCTL_FB_SET_SCALE_PARAM   0x80080d00U
#define IOCTL_FB_SET_SCALE_ENABLE  0x20000d04U
#define IOCTL_FB_WAITFORVSYNC      0x80044620U

#define HCGE_FMT_RGB565            0x214612U
#define HCGE_SMF_ALL               0x00010000U
#define HCGE_BLIT_ROTATE90         0x00001000U
#define HCGE_BLIT_ROTATE180        0x00002000U
#define HCGE_BLIT_ROTATE270        0x00004000U

#define MAX_RING 4

struct dis_screen_info { uint32_t distype, reserved; uint16_t width, height; };
struct hcfb_scale_param { uint16_t h_div, v_div, h_mul, v_mul; };

struct hcge_rect {
    int x, y, w, h;
};

typedef int  (*pfn_hcge_open)(void **ctx);
typedef void (*pfn_hcge_close)(void *ctx);
typedef void (*pfn_hcge_state_init)(void *state);
typedef void (*pfn_hcge_set_state)(void *ctx, void *state, uint32_t flags);
typedef char (*pfn_hcge_blit)(void *ctx, struct hcge_rect *src_rect, int dx, int dy);
typedef int  (*pfn_hcge_engine_sync)(void *ctx);

typedef struct {
    int fb_fd;
    struct fb_fix_screeninfo fi;
    struct fb_var_screeninfo vi;
    uint8_t *fb_mem;

    int src_w, src_h, fb_w, fb_h, screen_w, screen_h;
    uint32_t frame_bytes;

    int num_ring, cur_ring;
    uint8_t  *ring_vaddr[MAX_RING];
    uint32_t  ring_paddr[MAX_RING];
    
    uint8_t  *src_stage_vaddr;
    uint32_t  src_stage_paddr;
    
    void *ge_lib;
    void *ge_ctx;
    pfn_hcge_open        ge_open;
    pfn_hcge_close       ge_close;
    pfn_hcge_state_init  ge_state_init;
    pfn_hcge_set_state   ge_set_state;
    pfn_hcge_blit        ge_blit;
    pfn_hcge_engine_sync ge_engine_sync;

    int rotate_deg, h_flip, v_flip, use_vsync;
} drawsf3000_ctx_t;

static drawsf3000_ctx_t g_ctx;
static int g_inited = 0;

static uint32_t read_dtb_u32(const char *path)
{
    uint8_t b[4] = {0};
    int fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    ssize_t n = read(fd, b, 4);
    close(fd);
    return (n == 4) ? (((uint32_t)b[0]<<24)|((uint32_t)b[1]<<16)|((uint32_t)b[2]<<8)|b[3]) : 0;
}

static void read_rotation_from_dtb(int *rot_deg, int *h_flip, int *v_flip)
{
    char status[16] = {0};
    *rot_deg = *h_flip = *v_flip = 0;
    int fd = open("/proc/device-tree/hcrtos/rotate/status", O_RDONLY);
    if (fd < 0) return;
    ssize_t n = read(fd, status, sizeof(status) - 1);
    close(fd);
    if (n <= 0 || strcmp(status, "okay") != 0) return;

    *rot_deg = (int)read_dtb_u32("/proc/device-tree/hcrtos/rotate/rotate");
    *h_flip  = (read_dtb_u32("/proc/device-tree/hcrtos/rotate/h_flip") != 0);
    *v_flip  = (read_dtb_u32("/proc/device-tree/hcrtos/rotate/v_flip") != 0);
}

static void ge_init(void)
{
    
    dlopen("libm.so.6", RTLD_NOW | RTLD_GLOBAL);
    dlopen("libm.so", RTLD_NOW | RTLD_GLOBAL);

    g_ctx.ge_lib = dlopen("/mnt/sdcard/rootfs/usr/lib32/libge.so", RTLD_NOW);
    if (!g_ctx.ge_lib) {
        g_ctx.ge_lib = dlopen("libge.so", RTLD_NOW);
    }
    if (!g_ctx.ge_lib) {
        LOG("dlopen(libge.so) failed: %s (fallback to CPU)", dlerror());
        return;
    }

    g_ctx.ge_open        = (pfn_hcge_open)dlsym(g_ctx.ge_lib, "hcge_open");
    g_ctx.ge_close       = (pfn_hcge_close)dlsym(g_ctx.ge_lib, "hcge_close");
    g_ctx.ge_state_init  = (pfn_hcge_state_init)dlsym(g_ctx.ge_lib, "hcge_state_init");
    g_ctx.ge_set_state   = (pfn_hcge_set_state)dlsym(g_ctx.ge_lib, "hcge_set_state");
    g_ctx.ge_blit        = (pfn_hcge_blit)dlsym(g_ctx.ge_lib, "hcge_blit");
    g_ctx.ge_engine_sync = (pfn_hcge_engine_sync)dlsym(g_ctx.ge_lib, "hcge_engine_sync");

    if (!g_ctx.ge_open || !g_ctx.ge_close || !g_ctx.ge_state_init ||
        !g_ctx.ge_set_state || !g_ctx.ge_blit || !g_ctx.ge_engine_sync) {
        LOG("dlsym libge failed (fallback to CPU)");
        dlclose(g_ctx.ge_lib);
        g_ctx.ge_lib = NULL;
        return;
    }

    if (g_ctx.ge_open(&g_ctx.ge_ctx) != 0 || !g_ctx.ge_ctx) {
        LOG("hcge_open failed (fallback to CPU)");
        dlclose(g_ctx.ge_lib);
        g_ctx.ge_lib = NULL;
        g_ctx.ge_ctx = NULL;
        return;
    }

    LOG("HW 2D GE accelerator initialized");
}

static void ge_shutdown(void)
{
    if (g_ctx.ge_ctx && g_ctx.ge_close) {
        g_ctx.ge_close(g_ctx.ge_ctx);
        g_ctx.ge_ctx = NULL;
    }
    if (g_ctx.ge_lib) {
        dlclose(g_ctx.ge_lib);
        g_ctx.ge_lib = NULL;
    }
}


static int ge_blit_rotate(uint32_t src_phys, int src_w, int src_h, int src_pitch,
                          uint32_t dst_phys, int dst_w, int dst_h, int dst_pitch,
                          int hw_rot_deg)
{
    if (!g_ctx.ge_ctx) return -1;

    uint8_t *ctx = (uint8_t *)g_ctx.ge_ctx;
    memset(ctx, 0, 0xe0);

    uint32_t blit_flags = 0;
    if (hw_rot_deg == 90)       blit_flags = HCGE_BLIT_ROTATE90;   
    else if (hw_rot_deg == 180) blit_flags = HCGE_BLIT_ROTATE180;  
    else if (hw_rot_deg == 270) blit_flags = HCGE_BLIT_ROTATE270;  

    *(uint32_t *)(ctx + 0x00) = 0;
    *(uint32_t *)(ctx + 0x08) = HCGE_SMF_ALL;
    *(uint32_t *)(ctx + 0x0c) = blit_flags;

    
    *(uint32_t *)(ctx + 0x48) = HCGE_FMT_RGB565;
    *(int      *)(ctx + 0x4c) = dst_w;
    *(int      *)(ctx + 0x50) = dst_h;

    
    *(uint32_t *)(ctx + 0x5c) = HCGE_FMT_RGB565;
    *(int      *)(ctx + 0x60) = src_w;
    *(int      *)(ctx + 0x64) = src_h;

    
    *(uint32_t *)(ctx + 0xa0) = 5;
    *(uint32_t *)(ctx + 0xa4) = 1;

    
    *(uint32_t *)(ctx + 0xb0) = dst_phys;
    *(int      *)(ctx + 0xb4) = dst_pitch;

    *(uint32_t *)(ctx + 0xb8) = src_phys;
    *(int      *)(ctx + 0xbc) = src_pitch;

    
    *(uint32_t *)(ctx + 0xc8) = 0;
    g_ctx.ge_set_state(ctx, ctx, HCGE_SMF_ALL);

    struct hcge_rect src_rc = { 0, 0, src_w, src_h };
    char ok = g_ctx.ge_blit(ctx, &src_rc, 0, 0);

    static int first_log = 1;
    if (first_log) {
        first_log = 0;
        LOG("ge_blit first call: ok=%d rot=%d src_p=0x%08x dst_p=0x%08x",
            (int)ok, hw_rot_deg, src_phys, dst_phys);
    }

    if (!ok) return -1;

    g_ctx.ge_engine_sync(ctx);
    return 0;
}

static void fill_phys_rect(uint16_t *fb, int rx, int ry, int rw, int rh, uint16_t color)
{
    if (rw <= 0 || rh <= 0) return;
    uint32_t color32 = ((uint32_t)color << 16) | color;

    for (int yy = ry; yy < ry + rh; yy++) {
        uint16_t *row = fb + yy * g_ctx.fb_w + rx;
        int count = rw;
        if (((uintptr_t)row & 3) && count > 0) {
            *row++ = color;
            count--;
        }
        uint32_t *row32 = (uint32_t *)row;
        while (count >= 2) {
            *row32++ = color32;
            count -= 2;
        }
        if (count > 0)
            *(uint16_t *)row32 = color;
    }
}


static void rotate_270_cpu(const uint8_t *src_bytes, int src_pitch, int src_w, int src_h, uint16_t *dst)
{
    const int TILE = 16;
    for (int ty = 0; ty < src_h; ty += TILE) {
        int max_y = (ty + TILE <= src_h) ? (ty + TILE) : src_h;
        for (int tx = 0; tx < src_w; tx += TILE) {
            int max_x = (tx + TILE <= src_w) ? (tx + TILE) : src_w;
            for (int y = ty; y < max_y; y++) {
                const uint16_t *srow = (const uint16_t *)(src_bytes + y * src_pitch);
                int dx = y;
                for (int x = tx; x < max_x; x++) {
                    int dy = (src_w - 1) - x;
                    dst[dy * src_h + dx] = srow[x];
                }
            }
        }
    }
}

static void rotate_90_cpu(const uint8_t *src_bytes, int src_pitch, int src_w, int src_h, uint16_t *dst)
{
    const int TILE = 16;
    for (int ty = 0; ty < src_h; ty += TILE) {
        int max_y = (ty + TILE <= src_h) ? (ty + TILE) : src_h;
        for (int tx = 0; tx < src_w; tx += TILE) {
            int max_x = (tx + TILE <= src_w) ? (tx + TILE) : src_w;
            for (int y = ty; y < max_y; y++) {
                const uint16_t *srow = (const uint16_t *)(src_bytes + y * src_pitch);
                int dx = (src_h - 1) - y;
                for (int x = tx; x < max_x; x++) {
                    int dy = x;
                    dst[dy * src_h + dx] = srow[x];
                }
            }
        }
    }
}

static void rotate_180_cpu(const uint8_t *src_bytes, int src_pitch, int src_w, int src_h, uint16_t *dst)
{
    for (int y = 0; y < src_h; y++) {
        const uint16_t *srow = (const uint16_t *)(src_bytes + y * src_pitch);
        uint16_t *drow = dst + (src_h - 1 - y) * src_w;
        for (int x = 0; x < src_w; x++) {
            drow[src_w - 1 - x] = srow[x];
        }
    }
}

int drawsf3000_init(int width, int height, int use_vsync)
{
    if (g_inited) {
        drawsf3000_shutdown();
    }
    memset(&g_ctx, 0, sizeof(g_ctx));

    g_ctx.fb_fd = -1;
    g_ctx.src_w = width;
    g_ctx.src_h = height;
    g_ctx.use_vsync = use_vsync;
    g_inited = 1;

    read_rotation_from_dtb(&g_ctx.rotate_deg, &g_ctx.h_flip, &g_ctx.v_flip);
    int is_rot = (g_ctx.rotate_deg == 90 || g_ctx.rotate_deg == 270);
    g_ctx.fb_w = is_rot ? height : width;
    g_ctx.fb_h = is_rot ? width : height;
    g_ctx.screen_w = g_ctx.fb_w;
    g_ctx.screen_h = g_ctx.fb_h;

    int dis_fd = open("/dev/dis", O_RDWR);
    if (dis_fd >= 0) {
        struct dis_screen_info dsi = { 1, 0, 0, 0 };
        if (ioctl(dis_fd, IOCTL_DIS_GET_SCREEN_INFO, &dsi) == 0 &&
            dsi.width && dsi.height) {
            g_ctx.screen_w = dsi.width;
            g_ctx.screen_h = dsi.height;
        }
        close(dis_fd);
    }

    if ((g_ctx.fb_fd = open("/dev/fb0", O_RDWR)) < 0) {
        drawsf3000_shutdown();
        return -1;
    }

    ioctl(g_ctx.fb_fd, FBIOBLANK, 1);

    if (ioctl(g_ctx.fb_fd, FBIOGET_FSCREENINFO, &g_ctx.fi) < 0 ||
        ioctl(g_ctx.fb_fd, FBIOGET_VSCREENINFO, &g_ctx.vi) < 0) {
        drawsf3000_shutdown();
        return -1;
    }

    g_ctx.fb_mem = mmap(
        NULL,
        g_ctx.fi.smem_len,
        PROT_READ | PROT_WRITE,
        MAP_SHARED,
        g_ctx.fb_fd,
        0
    );
    if (g_ctx.fb_mem == MAP_FAILED) {
        g_ctx.fb_mem = NULL;
        drawsf3000_shutdown();
        return -1;
    }

    memset(g_ctx.fb_mem, 0, g_ctx.fi.smem_len);
    g_ctx.frame_bytes = (uint32_t)(g_ctx.fb_w * g_ctx.fb_h * 2);
    int total_slots = (int)(g_ctx.fi.smem_len / g_ctx.frame_bytes);
    if (total_slots < 2) {
        drawsf3000_shutdown();
        return -1;
    }

    if (total_slots >= 3) {
        g_ctx.num_ring = total_slots - 1;
        if (g_ctx.num_ring > MAX_RING) {
            g_ctx.num_ring = MAX_RING;
        }
        size_t stage_off = (size_t)g_ctx.num_ring * g_ctx.frame_bytes;
        g_ctx.src_stage_vaddr = g_ctx.fb_mem + stage_off;
        g_ctx.src_stage_paddr = (uint32_t)g_ctx.fi.smem_start + (uint32_t)stage_off;
    } else {
        g_ctx.num_ring = total_slots;
    }

    for (int i = 0; i < g_ctx.num_ring; i++) {
        size_t off = (size_t)i * g_ctx.frame_bytes;
        g_ctx.ring_vaddr[i] = g_ctx.fb_mem + off;
        g_ctx.ring_paddr[i] = (uint32_t)g_ctx.fi.smem_start + (uint32_t)off;
    }

    g_ctx.vi.xres = g_ctx.vi.xres_virtual = (uint32_t)g_ctx.fb_w;
    g_ctx.vi.yres = (uint32_t)g_ctx.fb_h;
    g_ctx.vi.yres_virtual = (uint32_t)(g_ctx.fb_h * g_ctx.num_ring);
    g_ctx.vi.xoffset = g_ctx.vi.yoffset = 0;
    g_ctx.vi.bits_per_pixel = 16;
    g_ctx.vi.red.length = g_ctx.vi.blue.length = 5;
    g_ctx.vi.green.length = 6;
    g_ctx.vi.transp.length = 0;

    if (ioctl(g_ctx.fb_fd, FBIOPUT_VSCREENINFO, &g_ctx.vi) < 0) {
        drawsf3000_shutdown();
        return -1;
    }

    ioctl(g_ctx.fb_fd, FBIOPAN_DISPLAY, &g_ctx.vi);
    ioctl(g_ctx.fb_fd, IOCTL_FB_SET_SCALE_ENABLE, 1);

    struct hcfb_scale_param sp = {
        (uint16_t)g_ctx.fb_w,
        (uint16_t)g_ctx.fb_h,
        (uint16_t)g_ctx.screen_w,
        (uint16_t)g_ctx.screen_h
    };
    ioctl(g_ctx.fb_fd, IOCTL_FB_SET_SCALE_PARAM, &sp);

    uint32_t zero = 0;
    ioctl(g_ctx.fb_fd, IOCTL_FB_WAITFORVSYNC, &zero);
    ioctl(g_ctx.fb_fd, FBIOBLANK, 0);

    if (g_ctx.src_stage_vaddr) {
        ge_init();
    }

    LOG(
        "init OK: fb=%dx%d screen=%dx%d rot=%d ring=%d ge=%s",
        g_ctx.fb_w, g_ctx.fb_h,
        g_ctx.screen_w, g_ctx.screen_h,
        g_ctx.rotate_deg, g_ctx.num_ring,
        g_ctx.ge_ctx ? "ON" : "OFF"
    );
    return 0;
}

uint16_t *drawsf3000_get_buffer(void)
{
    if (!g_inited || g_ctx.fb_fd < 0) {
        return NULL;
    }
    return (uint16_t *)g_ctx.ring_vaddr[g_ctx.cur_ring];
}

void drawsf3000_clear(uint16_t color)
{
    uint16_t *fb = drawsf3000_get_buffer();
    if (fb) {
        fill_phys_rect(fb, 0, 0, g_ctx.fb_w, g_ctx.fb_h, color);
    }
}

void drawsf3000_pixel(int x, int y, uint16_t color)
{
    uint16_t *fb = drawsf3000_get_buffer();
    if (!fb || (unsigned)x >= (unsigned)g_ctx.src_w ||
        (unsigned)y >= (unsigned)g_ctx.src_h) {
        return;
    }

    if (g_ctx.rotate_deg == 270) {
        fb[x * g_ctx.fb_w + (g_ctx.src_h - 1 - y)] = color;
    } else if (g_ctx.rotate_deg == 90) {
        fb[(g_ctx.src_w - 1 - x) * g_ctx.fb_w + y] = color;
    } else {
        fb[y * g_ctx.fb_w + x] = color;
    }
}

void drawsf3000_fill_rect(int x, int y, int w, int h, uint16_t color)
{
    uint16_t *fb = drawsf3000_get_buffer();
    if (!fb || w <= 0 || h <= 0) {
        return;
    }

    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = (x + w > g_ctx.src_w) ? g_ctx.src_w : (x + w);
    int y1 = (y + h > g_ctx.src_h) ? g_ctx.src_h : (y + h);
    int cw = x1 - x0;
    int ch = y1 - y0;
    if (cw <= 0 || ch <= 0) {
        return;
    }

    int rx = x0, ry = y0, rw = cw, rh = ch;
    if (g_ctx.rotate_deg == 270) {
        rx = g_ctx.src_h - y1;
        ry = x0;
        rw = ch;
        rh = cw;
    } else if (g_ctx.rotate_deg == 90) {
        rx = y0;
        ry = g_ctx.src_w - x1;
        rw = ch;
        rh = cw;
    }
    fill_phys_rect(fb, rx, ry, rw, rh, color);
}

int drawsf3000_present(void)
{
    if (g_ctx.fb_fd < 0) {
        return -1;
    }

    int idx = g_ctx.cur_ring;
    cacheflush((char *)g_ctx.ring_vaddr[idx], (int)g_ctx.frame_bytes, DCACHE);
    g_ctx.vi.yoffset = (uint32_t)(idx * g_ctx.fb_h);
    ioctl(g_ctx.fb_fd, FBIOPAN_DISPLAY, &g_ctx.vi);

    if (g_ctx.use_vsync) {
        uint32_t zero = 0;
        ioctl(g_ctx.fb_fd, IOCTL_FB_WAITFORVSYNC, &zero);
    }

    g_ctx.cur_ring = (idx + 1) % g_ctx.num_ring;
    return 0;
}

int drawsf3000_present_from(const void *src_rgb565, int src_pitch_bytes)
{
    if (g_ctx.fb_fd < 0 || !src_rgb565) {
        return -1;
    }

    const uint8_t *s = (const uint8_t *)src_rgb565;
    uint16_t *dst_v = drawsf3000_get_buffer();
    int row_bytes = g_ctx.src_w * 2;

    int hw_rot = 0;
    if (g_ctx.rotate_deg == 270) {
        hw_rot = 270;
    } else if (g_ctx.rotate_deg == 90) {
        hw_rot = 90;
    } else if (g_ctx.h_flip && g_ctx.v_flip) {
        hw_rot = 180;
    }

    if (hw_rot != 0 && g_ctx.ge_ctx && g_ctx.src_stage_vaddr) {
        if (src_pitch_bytes == row_bytes) {
            memcpy(g_ctx.src_stage_vaddr, s, g_ctx.frame_bytes);
        } else {
            uint8_t *d = g_ctx.src_stage_vaddr;
            for (int y = 0; y < g_ctx.src_h; y++) {
                memcpy(d, s, (size_t)row_bytes);
                s += src_pitch_bytes;
                d += row_bytes;
            }
        }

        cacheflush(
            (char *)g_ctx.src_stage_vaddr,
            (int)g_ctx.frame_bytes,
            DCACHE
        );

        int idx = g_ctx.cur_ring;
        int blit_res = ge_blit_rotate(
            g_ctx.src_stage_paddr, g_ctx.src_w, g_ctx.src_h, row_bytes,
            g_ctx.ring_paddr[idx], g_ctx.fb_w, g_ctx.fb_h, g_ctx.fb_w * 2,
            hw_rot
        );

        if (blit_res == 0) {
            cacheflush(
                (char *)g_ctx.ring_vaddr[idx],
                (int)g_ctx.frame_bytes,
                DCACHE
            );
            g_ctx.vi.yoffset = (uint32_t)(idx * g_ctx.fb_h);
            ioctl(g_ctx.fb_fd, FBIOPAN_DISPLAY, &g_ctx.vi);

            if (g_ctx.use_vsync) {
                uint32_t zero = 0;
                ioctl(g_ctx.fb_fd, IOCTL_FB_WAITFORVSYNC, &zero);
            }

            g_ctx.cur_ring = (idx + 1) % g_ctx.num_ring;
            return 0;
        }
    }

    if (hw_rot == 90) {
        rotate_90_cpu(s, src_pitch_bytes, g_ctx.src_w, g_ctx.src_h, dst_v);
    } else if (hw_rot == 270) {
        rotate_270_cpu(s, src_pitch_bytes, g_ctx.src_w, g_ctx.src_h, dst_v);
    } else if (hw_rot == 180) {
        rotate_180_cpu(s, src_pitch_bytes, g_ctx.src_w, g_ctx.src_h, dst_v);
    } else {
        if (src_pitch_bytes == row_bytes) {
            memcpy(dst_v, s, g_ctx.frame_bytes);
        } else {
            uint8_t *d = (uint8_t *)dst_v;
            for (int y = 0; y < g_ctx.src_h; y++) {
                memcpy(d, s, (size_t)row_bytes);
                s += src_pitch_bytes;
                d += row_bytes;
            }
        }
    }

    return drawsf3000_present();
}

int drawsf3000_osd_enable(int enable)
{
    if (g_ctx.fb_fd < 0) {
        return -1;
    }
    return ioctl(g_ctx.fb_fd, FBIOBLANK, enable ? 0 : 1);
}

int drawsf3000_set_backlight(int value)
{
    int fd = open("/dev/backlight", O_RDWR);
    if (fd < 0) {
        return -1;
    }

    uint32_t v = (uint32_t)value;
    ssize_t w = write(fd, &v, sizeof(v));
    fsync(fd);
    close(fd);
    return (w == sizeof(v)) ? 0 : -1;
}

void drawsf3000_shutdown(void)
{
    ge_shutdown();

    if (g_ctx.fb_mem) {
        munmap(g_ctx.fb_mem, g_ctx.fi.smem_len);
        g_ctx.fb_mem = NULL;
    }

    if (g_ctx.fb_fd >= 0) {
        close(g_ctx.fb_fd);
        g_ctx.fb_fd = -1;
    }

    g_inited = 0;
}