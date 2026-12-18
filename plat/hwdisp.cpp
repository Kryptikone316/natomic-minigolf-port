/* sf3000-hwdisp implementation. dlopen's driver_sf3500.so, calls video_driver_*.
 * Driver scales src dims -> panel via HCGE DMA.
 */

#include "hwdisp.hpp"
#include "tfenv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>

/* Confirmed from this device's own real run.log (ccleste, 2026-10-16):
 * the actual video_driver_disp_frame canvas is 640x480, not 1280x720 - a
 * frame bigger than this in either dimension is silently rejected every
 * frame ("Frame is too large than screen size"), which reads as a plain
 * black screen with audio still playing. Matches the older ManicMiner/
 * TinySTG-era 640x480 finding; the 1280x720 value here was never actually
 * real-hardware-validated (supertux never got far enough to render a frame). */
#define HW_W    640
#define HW_H    480
#define HW_PITCH (HW_W * 2)
#define HW_BUFSZ (HW_W * HW_H * 2)

static void   *g_handle = NULL;
static int     g_active = 0;

typedef int  (*fn_init_t)(void);
typedef void (*fn_deinit_t)(void);
typedef int  (*fn_disp_t)(void *src, int w, int h, int pitch);

static fn_init_t   p_init   = NULL;
static fn_deinit_t p_deinit = NULL;
static fn_disp_t   p_disp   = NULL;

static unsigned short *g_pad_buf  = NULL;
static int       g_pad_cap  = 0;
static int       g_pad_w    = 0;
static int       g_pad_h    = 0;

static unsigned short *g_near_buf = NULL;

static int g_aspect_num = 0;
static int g_aspect_den = 0;
static int g_filter_nearest = 0;

int hwdisp_init(void) {
    if (g_active) return 0;

    /* driver.so itself is encrypted at rest on this device - the real usable
     * library on SF3500 is driver_sf3500.so (real ELF, exports
     * video_drivers_init/video_driver_deinit/video_driver_disp_frame). */
    tfenv_log_device("hwdisp");
    g_handle = dlopen(tfdriver_path(), RTLD_NOW | RTLD_GLOBAL);
    if (!g_handle) {
        fprintf(stderr, "hwdisp: dlopen %s failed: %s\n", tfdriver_path(), dlerror());
        return -1;
    }

    p_init   = (fn_init_t)  dlsym(g_handle, "video_drivers_init");
    p_deinit = (fn_deinit_t)dlsym(g_handle, "video_driver_deinit");
    p_disp   = (fn_disp_t)  dlsym(g_handle, "video_driver_disp_frame");

    if (!p_init || !p_deinit || !p_disp) {
        fprintf(stderr, "hwdisp: dlsym failed (init=%p deinit=%p disp=%p)\n",
                (void*)p_init, (void*)p_deinit, (void*)p_disp);
        dlclose(g_handle); g_handle = NULL;
        return -1;
    }

    int rv = p_init();
    if (rv <= 0) {
        fprintf(stderr, "hwdisp: video_drivers_init returned %d\n", rv);
        dlclose(g_handle); g_handle = NULL;
        return -1;
    }

    g_active = 1;
    fprintf(stderr, "hwdisp: HW path active (init rv=%d)\n", rv);
    return 0;
}

int hwdisp_active(void) { return g_active; }

void hwdisp_set_target_aspect(int num, int den) {
    g_aspect_num = num;
    g_aspect_den = den;
}

void hwdisp_set_filter(int nearest) {
    g_filter_nearest = nearest ? 1 : 0;
    if (g_filter_nearest && !g_near_buf) {
        g_near_buf = (unsigned short*)malloc(HW_BUFSZ);
        if (g_near_buf) memset(g_near_buf, 0, HW_BUFSZ);
    }
}

static int g_hint[256][4], g_hint_n = -1;
void hwdisp_hint_changed(const int (*rects)[4], int n) {
    if (n < 0 || n > 256) { g_hint_n = -1; return; }
    memcpy(g_hint, rects, (size_t)n * sizeof g_hint[0]);
    g_hint_n = n;
}

static void pad_horizontal(const void *src, int w, int h, int pitch_bytes, int pad_w) {
    int need = pad_w * h;
    if (need > g_pad_cap) {
        free(g_pad_buf);
        g_pad_cap = need + 4096;
        g_pad_buf = (unsigned short*)malloc(g_pad_cap * sizeof(unsigned short));
        g_pad_h   = 0;
        g_pad_w   = 0;
    }
    if (!g_pad_buf) return;

    int off_x = (pad_w - w) / 2;
    if (off_x < 0) off_x = 0;

    int whole = 1;
    if (pad_w != g_pad_w || h != g_pad_h) {
        memset(g_pad_buf, 0, (size_t)pad_w * h * sizeof(unsigned short));
        g_pad_w = pad_w;
        g_pad_h = h;
    } else if (g_hint_n >= 0) whole = 0;                  /* the buffer holds the picture before: bring it up to date */
    if (!whole) {
        for (int k = 0; k < g_hint_n; k++) {
            int rx = g_hint[k][0], ry = g_hint[k][1], rw = g_hint[k][2], rh = g_hint[k][3];
            if (rx < 0 || ry < 0 || rx + rw > w || ry + rh > h) continue;
            for (int y = ry; y < ry + rh; y++)
                memcpy(g_pad_buf + (size_t)y * pad_w + off_x + rx,
                       (const unsigned short *)((const char *)src + y * pitch_bytes) + rx, (size_t)rw * sizeof(unsigned short));
        }
        g_hint_n = -1;
        return;
    }
    g_hint_n = -1;

    for (int y = 0; y < h; y++) {
        const unsigned short *srow = (const unsigned short *)((const char *)src + y * pitch_bytes);
        unsigned short *drow = g_pad_buf + (size_t)y * pad_w + off_x;
        memcpy(drow, srow, (size_t)w * sizeof(unsigned short));
    }
}

void hwdisp_present(const void *src, int w, int h, int pitch_bytes) {
    if (!g_active || !p_disp || !src) return;

    if (g_filter_nearest && g_near_buf) {
        p_disp(g_near_buf, HW_W, HW_H, HW_PITCH);
        return;
    }

    if (g_aspect_num <= 0 || g_aspect_den <= 0) {
        p_disp((void *)src, w, h, pitch_bytes);
        return;
    }

    int pad_w = (h * g_aspect_num / g_aspect_den + 7) & ~7;      /* the DMA engine prefers round widths */
    if (pad_w > 854) pad_w = 854;       /* the panel is 854 wide; the driver drops any wider frame ("Frame is too large than screen size"), and 480 high 16:9 rounds up to 856 */
    if (pad_w <= w) {
        p_disp((void *)src, w, h, pitch_bytes);
        return;
    }

    pad_horizontal(src, w, h, pitch_bytes, pad_w);
    if (g_pad_buf && getenv("HWDISP_PADCHECK")) {
        static int told; if (!told) { told = 1; fprintf(stderr, "hwdisp: padding check is on\n"); }        /* test: the buffer kept from tick to tick must equal a fresh padding of this picture */
        int off_x = (pad_w - w) / 2, bad = 0;
        for (int y = 0; y < h && !bad; y++) {
            const unsigned short *srow = (const unsigned short *)((const char *)src + y * pitch_bytes);
            const unsigned short *drow = g_pad_buf + (size_t)y * pad_w;
            for (int x = 0; x < pad_w; x++) {
                unsigned short want = (x >= off_x && x < off_x + w) ? srow[x - off_x] : 0;
                if (drow[x] != want) { bad = 1; fprintf(stderr, "hwdisp: PADDED PICTURE DIFFERS at row %d, column %d\n", y, x); break; }
            }
        }
    }
    if (!g_pad_buf) {
        p_disp((void *)src, w, h, pitch_bytes);
        return;
    }
    p_disp(g_pad_buf, pad_w, h, pad_w * 2);
}

void hwdisp_deinit(void) {
    if (!g_active) return;
    if (p_deinit) p_deinit();
    if (g_pad_buf) { free(g_pad_buf); g_pad_buf = NULL; g_pad_cap = 0; g_pad_w = 0; g_pad_h = 0; }
    if (g_near_buf) { free(g_near_buf); g_near_buf = NULL; }
    if (g_handle) { dlclose(g_handle); g_handle = NULL; }
    p_init = NULL; p_deinit = NULL; p_disp = NULL;
    g_active = 0;
}
